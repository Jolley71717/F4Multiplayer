#include "server/ServerRun.h"

// Shared storage: who keeps each container, views of it, and the one pile (StorageBook.h, StoragePile.h).

namespace ServerParts
{
	// Shared storage (common/StorageBook.h): friends whose view of a container closed (its keeper's world reloaded, or they
	// left) are told so, and their game closes its menu.
	void ServerRun::tellViewsClosed(const std::vector<StorageBook::Closed>& a_closed)
	{
		for (const auto& closed : a_closed) {
			for (const auto& [key, other] : players) {
				if (other.welcomed && other.id == closed.viewer) {
					send(key, Protocol::Encode(Protocol::StorageRefusal{ closed.container, 0, 0, Protocol::STORAGE_NOT_NUMBERED, Protocol::StorageReason::kClosed }), true);
				}
			}
		}
	}

	// The supply lines of the workbenches a player's game keeps are forgotten as its world is (it loaded, said hello again
	// or left: StorageBook::Stale), and everyone is told; its game tells them again from its world (Storage's ReportSupply).
	void ServerRun::forgetLinks(const Player& a_player)
	{
		for (auto it = benchLinks.begin(); it != benchLinks.end();) {
			if (storage.KeeperOf(it->first) != a_player.id) {
				++it;
				continue;
			}
			broadcast(Protocol::Encode(Protocol::BenchLinks{ it->first, {} }, Protocol::MessageType::kBenchLinks), true, a_player.key);
			it = benchLinks.erase(it);
		}
	}

	// A player's own views of storage others keep close (their world loaded: it settles before they view again).
	void ServerRun::closeOwnViews(const Player& a_player)
	{
		for (const auto container : storage.CloseViews(a_player.id)) {
			send(a_player.key, Protocol::Encode(Protocol::StorageRefusal{ container, 0, 0, Protocol::STORAGE_NOT_NUMBERED, Protocol::StorageReason::kClosed }), true);
		}
	}

	// Whose game keeps storage containers, in packets. a_to = 0: everyone.
	void ServerRun::sendStorageOwners(const std::vector<Protocol::StorageOwner>& a_owners, ConnectionKey a_to)
	{
		Protocol::ForEachChunk(a_owners, Protocol::MAX_STORAGE_OWNERS_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			const auto packet = Protocol::Encode(Protocol::StorageOwners{ { a_first, a_last } });
			if (a_to) {
				send(a_to, packet, true);
			} else {
				broadcast(packet, true, 0);
			}
		});
	}

	// ---- the one pile (common/StoragePile.h) ----

	// Friends' stashes go into the host's containers now. (What the pile's book holds is handed out whether or not they do.)
	bool ServerRun::pileOn()
	{
		return options.storagePile && options.rules.sharedStorage;
	}

	// The book of shares goes on while the session keeps storage, also with the switch off.
	bool ServerRun::pileKept()
	{
		return options.storagePile && options.rules.KeepsStorage();
	}

	// The book is told how much of the session's log is used before it judges whether something fits: the pile may use a third
	// of it, every share's way back included, and ordinary loot always keeps the rest.
	void ServerRun::pileLog()
	{
		pile.SetLog(changesUsed(), maxWorldEntries, maxWorldEntries / 3);
	}

	// The log has no room for a_more changes, what the shares need to come back aside.
	bool ServerRun::logFull(std::size_t a_more)
	{
		return changesUsed() + pile.Reserved() + a_more > maxWorldEntries;
	}

	// What a container holds of an item, while the book of storage knows.
	std::optional<std::int64_t> ServerRun::heldNow(std::uint32_t a_container, std::uint32_t a_item)
	{
		return storage.Fresh(a_container) ? std::optional{ storage.Held(a_container, a_item) } : std::nullopt;
	}

	// Changes numbered from a_first on by the server itself go to every game, the marks of those that are the pile's before them; to one
	// whose player may not use the container with nothing in them (hidesChange).
	void ServerRun::sendNumbered(std::size_t a_first)
	{
		if (a_first >= containerChanges.size()) {
			return;
		}
		const auto changes = std::span{ std::as_const(containerChanges) }.subspan(a_first);
		const auto marks = pile.Marks(static_cast<std::uint32_t>(a_first));
		const auto packed = [](const std::vector<Protocol::PileMark>& a_marks, std::span<const Protocol::IndexedContainerChange> a_changes) {
			std::vector<std::vector<std::uint8_t>> packets;
			Protocol::ForEachChunk(a_marks, Protocol::MAX_PILE_MARKS, [&](auto a_begin, auto a_end, bool) { packets.push_back(Protocol::Encode(Protocol::PileMarks{ { a_begin, a_end } })); });
			for (const auto& change : a_changes) {
				packets.push_back(Protocol::Encode(change));
			}
			return packets;
		};
		const auto whole = packed(marks, changes);
		for (auto& [key, other] : players) {
			if (!other.welcomed || other.worldStateOwed || !other.waitingHello.empty()) {
				continue;
			}
			const bool hides = std::ranges::any_of(changes, [&](const auto& a_change) { return hidesChange(other, a_change); });
			auto       theirs = hides ? std::vector(changes.begin(), changes.end()) : std::vector<Protocol::IndexedContainerChange>{};
			auto       theirMarks = hides ? marks : std::vector<Protocol::PileMark>{};
			for (auto& change : theirs) {
				change = containerChangeFor(change, other);
			}
			hideMarks(other, theirMarks);
			tellGearIn(other, hides ? std::span<const Protocol::IndexedContainerChange>{ theirs } : changes);
			for (const auto& packet : hides ? packed(theirMarks, theirs) : whole) {
				send(key, packet, true);
			}
		}
	}

	// The book found that a player's world owes the pile more or less of an item (StoragePile::Book::Debt): the true copy follows,
	// and what nobody can pay for is logged, never taken from another player's share. sendNumbered tells the games.
	void ServerRun::pileDebt(std::uint32_t a_player, std::uint32_t a_container, std::uint32_t a_item, std::int32_t a_count, std::int64_t a_unpaid)
	{
		if (a_unpaid != 0) {
			pileUnpaid += a_unpaid;
			touched();
			log(std::format("server: player {}'s world owes storage {:08X} {} of {:08X}, which their loaded save has again; {} of them {}", a_player, a_container,
				pile.Owes(a_player, a_container, a_item), a_item, std::abs(a_unpaid), a_unpaid > 0 ? "are not theirs or nobody's there and can't be taken back" : "that nobody could pay for are paid now"));
		}
		if (a_count != 0) {
			const Protocol::ContainerChange change{ a_container, a_item, a_count };
			log(std::format("server: player {}'s world owes storage {:08X} {} of {:08X}: {} {} the shared pile for it", a_player, a_container, pile.Owes(a_player, a_container, a_item), a_item,
				std::abs(a_count), a_count < 0 ? "come out of" : "go back into"));
			numberByNobody(change);
			pile.Fitted(change, heldNow(a_container, a_item));
		}
	}

	// ---- weapons and armor in it (common/GearTable.h) ----

	// Whether the rule is on doesn't matter here: it can come on as the session runs, and a name missed until then would leave a gap
	// that shifts all of that game's later ones. Nothing is shown while it is off (handleViewStorage). Nor does the option matter once
	// the session has numbers: its log and its pile hold them, and no game could say what they are.
	bool ServerRun::gearOn()
	{
		return gearKept || gearOpen();
	}

	// The rule is on: friends are shown the guns there, and theirs go in. (gearOn without it: the session has numbers, and what is a
	// friend's goes home, pileWork.)
	bool ServerRun::gearOpen()
	{
		return options.storagePile && options.rules.storageGear;
	}

	// A game says what its own next numbers stand for. Not against the event budget: one left out would shift every later number of
	// theirs. What it can cost is bounded all the same, by the names a connection may give (Protocol::MAX_GEAR_NUMBERS).
	void ServerRun::handleNameGear(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed || !gearOn()) {
			return;
		}
		const auto names = Protocol::DecodeGearNames(a_data);
		if (!names || names->first != a_player.gearNames.Size() + 1) {
			// Every later one is dropped with it, and so is each listing, move and stash that has one of them.
			const auto expected = a_player.gearNames.Size() + 1;
			refusedOnce(a_player, "names of weapons and armor", names ? std::format("they start at {}, and {} was expected", names->first, expected) : std::format("they can't be read, and {} was expected", expected));
			return;
		}
		for (const auto& entry : names->entries) {
			const auto before = gear.Size();
			const bool mayAdd = a_player.local || gearAdded[a_player.id].classes < MAX_GEAR_ADDED;
			const auto number = gear.Number(entry, mayAdd);  // (0 for a blank one)
			if (gear.Size() != before && !a_player.local) {
				++gearAdded[a_player.id].classes;
			}
			if (number == 0 && !mayAdd && !Protocol::IsBlankGear(entry) && !std::exchange(gearAdded[a_player.id].fullLogged, true)) {
				log(std::format("server: player {} has added {} kinds of weapons and armor to shared storage's table, their share; no more new ones of theirs can go in", a_player.id, MAX_GEAR_ADDED));
			}
			if (number == 0 && mayAdd && !Protocol::IsBlankGear(entry) && gear.Size() >= GearTable::MAX_ENTRIES && !std::exchange(gearFullLogged, true)) {
				log(std::format("server: shared storage's table of weapons and armor is full ({} kinds); no new kind can go in, from anybody", gear.Size()));
			}
			if (!a_player.gearNames.Add(number)) {
				return;  // (never: the decoder takes no number past the last)
			}
		}
	}

	// A game's own number for a weapon or armor as the session's. 0: it never named it, or it got none.
	std::uint32_t ServerRun::sessionGear(const Player& a_player, std::uint32_t a_item)
	{
		return gearOn() ? a_player.gearNames.Of(Protocol::OwnGearNumber(a_item)) : 0;
	}

	// The gear in the host's listing, from its game's own numbers to the session's. One that was named and got no number is left out.
	// Two of its own may be one of the session's (a name loses what can't be shown on its way): the book adds them up (List).
	//
	// False: one of them its game never named, and nothing of the listing may be used. Left out, that gun would look like one the host
	// took, and what is missing there can come off a friend's share.
	bool ServerRun::listGear(Player& a_player, Protocol::StorageListing& a_listing)
	{
		if (gearOn()) {
			for (const auto& stack : a_listing.stacks) {
				if (Protocol::IsGearNumber(stack.item) && Protocol::OwnGearNumber(stack.item) > a_player.gearNames.Size()) {
					refusedOnce(a_player, "storage listing with a weapon or armor it never named", std::format("{} of {:08X} at {:08X}", stack.count, stack.item, a_listing.container));
					return false;
				}
			}
		}
		std::erase_if(a_listing.stacks, [&](Protocol::StorageStack& a_stack) {
			if (!Protocol::IsGearNumber(a_stack.item)) {
				return false;
			}
			a_stack.item = sessionGear(a_player, a_stack.item);
			return a_stack.item == 0;
		});
		return true;
	}

	// Whether a player's game has what an item of the session's is made of: for a weapon or armor its base and every mod on it, as a
	// copy without one of them would be another gun. Nothing is held against a game whose plugins aren't known (numberingOf).
	bool ServerRun::canHold(std::uint32_t a_player, std::uint32_t a_item)
	{
		if (const auto entry = gearOn() ? gear.Find(a_item) : nullptr) {
			return canHoldGear(a_player, *entry);
		}
		if ((a_item >> 24) == 0xFF) {
			return false;  // made in one game alone: no other has it
		}
		const auto player = playerById(a_player);
		const auto numbering = player ? numberingOf(*player) : nullptr;
		return !numbering || numbering->ToLocal(a_item).has_value();
	}

	bool ServerRun::canHoldGear(std::uint32_t a_player, const Protocol::GearEntry& a_entry)
	{
		const auto player = playerById(a_player);
		const auto numbering = player ? numberingOf(*player) : nullptr;
		if (!numbering) {
			return true;
		}
		const auto has = [&](std::uint32_t a_form) { return numbering->ToLocal(a_form).has_value(); };
		return has(a_entry.base) && std::ranges::all_of(a_entry.mods, has, &Protocol::ItemMod::mod);
	}

	// ---- gifts in the pile's containers (common/DropStore.h) ----

	// What a gift is in the pile: the session's number for it, if its container is one of the pile's and it can go in now. 0: it stays
	// a gift, anyone's to take. Only while the host's game has listed the container: what a friend sees there is that listing, and a
	// host that isn't here couldn't say whether it has the gift's mods.
	std::uint32_t ServerRun::giftGear(const Protocol::DroppedItem& a_gift)
	{
		const auto container = a_gift.holder;
		const auto keeper = storage.KeeperOf(container);
		if (!keeper || !storage.Fresh(container) || !pile.Knows(container) || pileReleasing.contains(container)) {
			return 0;
		}
		const auto  entry = GearTable::EntryOf(a_gift);
		const auto  stays = [&](std::string_view a_why) {
			if (!std::exchange(giftStaysLogged, true)) {
				log(std::format("server: gift {} ({:08X}) in shared storage {:08X} stays a gift: {}", a_gift.dropId, a_gift.base, container, a_why));
			}
			return 0u;
		};
		if (!canHoldGear(*keeper, entry)) {
			return stays("the host's game lacks a mod it is made of");
		}
		if (logFull()) {
			return stays("the session's container table is full");
		}
		if (!drops.PileHasRoom()) {
			return stays("there are too many in the pile");
		}
		const auto number = gear.Number(entry);  // (one that isn't used after all stays in the table: numbers are never given back)
		if (number == 0) {
			return stays("the table of weapons and armor is full");
		}
		return storage.HasPlace(container, number) ? number : stays("the container has no place for another kind of item");
	}

	// Gifts and the pile are put right with each other: those that lie in its containers go in, and one in it that a loaded world holds
	// comes out for that world, of what is nobody's there and never of a player's share. Each is a change by nobody.
	//
	// The changes and what the book of drops says of the gifts are in the session file before any game hears of them. Told first, the
	// host's game could save its chest with a gun that a server stopped right then still has lying as a gift: two of it. If the file
	// can't be written everything is as before, and it is tried again as the session's own save is, no sooner (SaveRetry): a host lists
	// its containers all the time, and each try copies three books and writes the file.
	void ServerRun::settleGifts()
	{
		if (!gearOn() || !pileKept() || !drops.MayBeForPile()) {
			return;
		}
		if (saveRetry.Failing() && !saveRetry.Due(Clock::now())) {
			giftsWait = true;  // (pileWork)
			return;
		}
		giftsWait = false;
		auto       back = drops.WantedBack();
		const bool wanted = !back.empty();
		std::erase_if(back, [&](const DropStore::Wanted& a_want) { return !storage.Fresh(a_want.container) || !pile.Knows(a_want.container); });
		std::vector<std::pair<Protocol::DroppedItem, std::uint32_t>> in;
		if (pileOn() && gearOpen() && !pileStopping) {
			bool any = false;
			drops.ForEachGift([&](const Protocol::DroppedItem& a_gift) {
				any = true;
				if (const auto item = giftGear(a_gift); item != 0) {
					in.push_back({ a_gift, item });
				}
			});
			if (!any && !wanted) {
				drops.NothingForPile();
			}
		}
		if (back.empty() && in.empty()) {
			return;
		}
		const auto first = containerChanges.size();
		const auto dropsBefore = drops;
		const auto storageBefore = storage;
		const auto pileBefore = pile;
		const auto number = [&](std::uint32_t a_container, std::uint32_t a_item, std::int32_t a_count) {
			const Protocol::ContainerChange change{ a_container, a_item, a_count };
			const auto                      index = numberByNobody(change);
			pile.Fitted(change, heldNow(a_container, a_item));
			return index;
		};
		std::vector<std::string> said;
		std::vector<std::uint32_t> gone;
		for (const auto& want : back) {
			if (logFull()) {
				break;  // it waits
			}
			const auto nobodys = StoragePile::Of(pile.SharesAt(want.container, want.item), StoragePile::NOBODY);
			const auto count = static_cast<std::int32_t>(std::clamp<std::int64_t>(nobodys, 0, want.count));
			if (count != 0) {
				number(want.container, want.item, -count);
			}
			const auto others = drops.OutOfPile(want.dropId, want.player);
			said.push_back(std::format("server: player {}'s world holds gift {} still, which was in shared storage {:08X}: {} of {} come out of it{}", want.player, want.dropId, want.container, count,
				want.count, count != want.count || others != 0 ? std::format("; {} are in two worlds now", want.count - count + static_cast<std::int64_t>(others) * want.count) : std::string{}));
		}
		for (const auto& [gift, item] : in) {
			if (logFull() || !drops.PileHasRoom() || !storage.HasPlace(gift.holder, item)) {
				continue;  // those before it took the last room
			}
			drops.IntoPile(gift.dropId, item, number(gift.holder, item, gift.count));
			gone.push_back(gift.dropId);
			said.push_back(std::format("server: gift {} ({:08X} x{}) is one of shared storage {:08X}'s own things now", gift.dropId, gift.base, gift.count, gift.holder));
		}
		if (said.empty()) {
			return;
		}
		touched();
		bool written = false;
		saveRequested = false;  // (this is that save)
		try {
			written = saveSession();
		} catch (const std::exception& e) {
			if (saveRetry.Failed(Clock::now())) {
				log(std::format("server: the session could not be saved: {}", e.what()));
			}
		}
		if (!written) {
			containerChanges.erase(containerChanges.begin() + static_cast<std::ptrdiff_t>(first), containerChanges.end());
			drops = dropsBefore;
			storage = storageBefore;
			pile = pileBefore;
			touched();
			giftsWait = true;
			return;
		}
		for (const auto id : gone) {
			broadcast(Protocol::Encode(Protocol::DropGone{ id, 0 }), true, 0);  // no player has it: each game's copy goes, and nothing else
		}
		sendNumbered(first);
		for (const auto& line : said) {
			log(line);
		}
	}

	// What the numbers among a_items stand for, those this connection wasn't told yet: before the message that has them.
	void ServerRun::tellGear(Player& a_player, const std::set<std::uint32_t>& a_items)
	{
		std::vector<Protocol::GearNumbers::Numbered> entries;  // in order, as the message has them
		for (const auto item : a_items) {
			if (const auto entry = gear.Find(item); entry && a_player.gearTold.insert(item).second) {
				entries.push_back({ item, *entry });
			}
		}
		Protocol::ForEachChunk(entries, Protocol::MAX_GEAR_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			send(a_player.key, Protocol::Encode(Protocol::GearNumbers{ { a_first, a_last } }), true);
		});
	}

	// ... among numbered changes: before each way one goes to a player (its echo, sendNumbered, a world state, what it was found short
	// of): the changes as that player is told them, so nothing is said of what a blank one was.
	void ServerRun::tellGearIn(Player& a_player, std::span<const Protocol::IndexedContainerChange> a_changes)
	{
		if (!gearOn()) {
			return;
		}
		std::set<std::uint32_t> items;
		for (const auto& numbered : a_changes) {
			if (Protocol::IsGearNumber(numbered.change.item)) {
				items.insert(numbered.change.item);
			}
		}
		tellGear(a_player, items);
	}

	// What a container holds, to a player who views it: the one way contents are sent.
	void ServerRun::showContents(Player& a_player, const Protocol::StorageListing& a_contents)
	{
		if (!gearOpen()) {
			auto contents = a_contents;
			std::erase_if(contents.stacks, [](const Protocol::StorageStack& a_stack) { return Protocol::IsGearNumber(a_stack.item); });
			send(a_player.key, Protocol::Encode(contents, Protocol::MessageType::kStorageContents), true);
			return;
		}
		tellGearOf(a_player, a_contents.stacks);
		send(a_player.key, Protocol::Encode(a_contents, Protocol::MessageType::kStorageContents), true);
	}

	// Shared storage (common/StorageBook.h). The host's game lists what one of its storage containers holds, and so claims
	// it; any other game's listing is nobody's truth and is ignored. The friends viewing it see it as it is now.
	void ServerRun::handleReportStorage(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!options.rules.KeepsStorage() || !allowEvent(a_player)) {
			return;
		}
		auto listing = Protocol::DecodeStorageListing(a_data);
		if (!listing) {
			return;
		}
		if (!listGear(a_player, *listing)) {
			return;
		}
		bool changed = false;
		const auto keptBy = storage.KeeperOf(listing->container);
		const auto listed = storage.List(a_player.id, a_player.local, *listing, containerChanges, &changed, [&](std::uint32_t a_index) {
			const auto mark = pile.MarkOf(a_index);
			return mark && mark->kind == Protocol::PileKind::kBack && mark->playerId == a_player.id;
		});
		storageShutDue = true;  // (what a closed container holds can go out now)
		const bool claimed = listed == StorageBook::Listed::kClaimed;
		switch (listed) {
		case StorageBook::Listed::kNotHost:
			return;
		case StorageBook::Listed::kFull:
			if (!std::exchange(storageFullLogged, true)) {
				log(std::format("server: {} storage containers are shared, the most there may be; others stay each player's own", storage.Size()));
			}
			return;
		case StorageBook::Listed::kClaimed:
		case StorageBook::Listed::kTaken:
			break;
		}
		if (changed) {
			touched();
			storageGivenBack.erase(listing->container);  // kept again: a move at it is checked by the book
			sendStorageOwners({ { listing->container, a_player.id, storage.Since(listing->container) } }, 0);
			// (Several identities may have the old keeper's player ID: a hello under another one on the same link keeps the ID. The rule
			// goes over from the one that made it, if it is one of them.)
			const bool handed = keptBy && *keptBy != a_player.id && std::ranges::any_of(identities, [&](const auto& a_entry) {
				return a_entry.second == *keptBy && storageAccess.HandOver(listing->container, a_entry.first, a_player.helloId);
			});
			if (handed) {
				tellAccess(a_player, listing->container);  // the host's word on it is this host's now
			}
			accessChanged();
		}
		if (claimed) {
			// What friends put in it before (ordinary loot then) comes back out of the true copy, after the games know who keeps
			// it (so theirs skip it) and before anyone views it: those items are in their own copies, or back in a world they
			// loaded, already (StorageBook::BeforeClaim). Numbered as changes by nobody, counted against the friend whose they are.
			std::size_t unput = 0;
			const auto  first = containerChanges.size();
			for (const auto& [change, player] : storage.BeforeClaim(listing->container, containerChanges)) {
				if (logFull()) {
					break;
				}
				++containersAuthored[player];
				const auto numbered = numberByNobody(change);
				if (pileKept()) {
					pile.Unput(numbered, player, -change.count);  // theirs alone now: their game is told, and may put it into the pile
				}
				unput += static_cast<std::size_t>(-static_cast<std::int64_t>(change.count));
			}
			sendNumbered(first);
			if (unput != 0) {
				log(std::format("server: storage {:08X} claimed: {} items friends put in it before go back out of the host's copy", listing->container, unput));
			}
		}
		if (pileKept()) {
			// What is lacking may be gone (settlers eat) or lie elsewhere (a script moved it): nothing is put back for it, and said.
			for (const auto& [item, count] : pile.Listed(listing->container, storage.HeldAll(listing->container), a_player.id, (listing->flags & Protocol::StorageListing::kHostUsed) != 0)) {
				log(std::format("server: storage {:08X} is listed with {} fewer of {:08X} than the shares of it: they come off what friends have there", listing->container, count, item));
			}
			touched();
		}
		settleGifts();  // (what lies in it goes in before anybody is shown what it holds)
		tellViewers(listing->container);
	}

	// What a container holds now, to the friends viewing it.
	void ServerRun::tellViewers(std::uint32_t a_container)
	{
		const auto viewers = storage.Viewers(a_container);
		if (viewers.empty()) {
			return;
		}
		const auto contents = storage.ContentsOf(a_container, static_cast<std::uint32_t>(containerChanges.size()));
		for (auto& [key, other] : players) {
			if (other.welcomed && std::ranges::contains(viewers, other.id)) {
				showContents(other, contents);
			}
		}
	}

	// An NPC in the host's game took something out of a container its game keeps (Protocol::OthersTook). Friends' shares stay whole:
	// what is over nobody's and the host's is put back (StoragePile::Book::OthersTook). Taken from the host's own game alone, for
	// a container it keeps. One its loaded world hasn't listed yet has its shares all the same. A weapon or armor comes with its game's
	// own number, and goes back in as the very one it was: each kind (base, mods, name, condition) has its own shares.
	void ServerRun::handleOthersTook(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!options.rules.KeepsStorage() || !allowEvent(a_player)) {
			return;
		}
		auto        took = Protocol::DecodeOthersTook(a_data);
		const bool  isGear = took && Protocol::IsGearNumber(took->item);
		// (With gear off no name is taken.)
		const char* why = !took                                                                     ? "that can't be" :
		                  !a_player.local                                                           ? "from a game that isn't the host's" :
		                  storage.KeeperOf(took->container) != a_player.id                          ? "at a container it doesn't keep" :
		                  isGear && Protocol::OwnGearNumber(took->item) > a_player.gearNames.Size() ? "of a weapon or armor it never named" :
		                                                                                              nullptr;
		if (why) {
			if (!std::exchange(a_player.othersTookRefused, true)) {
				log(std::format("server: player {} told of an NPC's take {}: left out", a_player.id, why));
			}
			return;
		}
		if (isGear) {
			took->item = sessionGear(a_player, took->item);
			if (took->item == 0) {
				return;  // named, but it got no number: in no listing, and nobody's share
			}
		}
		storage.OthersTook(took->container, took->item, took->count);
		const auto over = pileKept() ? pile.OthersTook(took->container, took->item, took->count) : 0;
		touched();
		tellViewers(took->container);
		if (over > 0) {
			log(std::format("server: an NPC took {} of {:08X} from storage {:08X}, {} of them friends': those are put back", took->count, took->item, took->container, over));
			putBackTaken();
		}
	}

	// What NPCs took of friends' shares goes back into the containers, each a change by nobody. What the log has no room for waits
	// here (not in the session file: a restart leaves it to the next listing, which finds it lacking).
	void ServerRun::putBackTaken()
	{
		const auto first = containerChanges.size();
		for (const auto& change : pile.ToPutBack()) {
			if (logFull()) {
				if (!std::exchange(putBackFullLogged, true)) {
					log("server: the session's log has no room to put back what an NPC took of friends' shares: it is kept until there is, or the server stops");
				}
				break;
			}
			numberByNobody(change);
			pile.PutBack(change, heldNow(change.container, change.item));
		}
		sendNumbered(first);
	}

	// The host's game gives back a container it kept (a workbench of a settlement its player no longer owns): nobody keeps
	// it from the next change on, the friends viewing it are told it closed, and every game hears it has no owner (an entry
	// of Protocol::StorageOwners with owner 0), the host's too: its game keeps the pile until that word, so what was
	// numbered before it still lands in the true copy. From the host's game alone, for one it keeps.
	void ServerRun::releaseStorage(std::uint32_t a_keeper, std::uint32_t a_container)
	{
		const auto closed = storage.Release(a_keeper, a_container, containerChanges.size());
		if (!closed) {
			return;
		}
		tellViewsClosed(*closed);
		if (benchLinks.erase(a_container) != 0) {
			broadcast(Protocol::Encode(Protocol::BenchLinks{ a_container, {} }, Protocol::MessageType::kBenchLinks), true, keyOfPlayer(a_keeper));
		}
		const auto now = Clock::now();
		std::erase_if(storageGivenBack, [&](const auto& a_entry) { return now - a_entry.second.at >= STORAGE_GIVEN_BACK_FOR; });
		if (!closed->empty() && storageGivenBack.size() < StorageBook::Book::MAX_CONTAINERS) {
			auto& given = storageGivenBack[a_container];
			given.viewers.clear();
			for (const auto& view : *closed) {
				given.viewers.push_back(view.viewer);
			}
			given.at = now;
		}
		touched();
		sendStorageOwners({ { a_container, 0, static_cast<std::uint32_t>(containerChanges.size()) } }, 0);
		accessChanged();
		log(std::format("server: storage {:08X} given back by the host's game: nobody keeps it from change {} on ({} views closed)", a_container,
			containerChanges.size(), closed->size()));
	}

	void ServerRun::handleReleaseStorage(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!options.rules.KeepsStorage() || !allowEvent(a_player)) {
			return;
		}
		const auto release = Protocol::DecodeStorageRelease(a_data);
		if (!release || !a_player.local || storage.KeeperOf(release->container) != a_player.id) {
			return;
		}
		// Friends' shares in it go out first, those of friends who are away too: handing one over is a numbered change, done in
		// their world as they come back (pileWork). Until then nobody views it.
		if (!pile.SharesOf(0, release->container).empty() || pile.Pending(0, release->container, containerChanges) != 0) {
			if (pileReleasing.emplace(release->container, Clock::now()).second) {
				for (const auto viewer : storage.Viewers(release->container)) {
					storage.Close(viewer, release->container);
					send(keyOfPlayer(viewer), Protocol::Encode(Protocol::StorageRefusal{ release->container, 0, 0, Protocol::STORAGE_NOT_NUMBERED, Protocol::StorageReason::kClosed }), true);
				}
			}
			return;
		}
		pile.Forget(release->container);
		releaseStorage(a_player.id, release->container);
	}

	// The keeper's game named the workbenches its supply lines link to one it keeps: kept, and told the others when it changed.
	// From the workbench's keeper alone (a game can't speak for a workbench it doesn't keep), at most one entry per container
	// the book keeps.
	void ServerRun::handleBenchLinks(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!options.rules.KeepsStorage() || !allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeBenchLinks(a_data);
		if (!report || storage.KeeperOf(report->bench) != a_player.id) {
			return;
		}
		const auto it = benchLinks.find(report->bench);
		if (it != benchLinks.end() ? it->second == report->links : report->links.empty()) {
			return;
		}
		if (it == benchLinks.end() && benchLinks.size() >= StorageBook::Book::MAX_CONTAINERS) {
			return;
		}
		if (report->links.empty()) {
			benchLinks.erase(report->bench);
		} else {
			benchLinks[report->bench] = report->links;
		}
		broadcast(Protocol::Encode(*report, Protocol::MessageType::kBenchLinks), true, a_player.key);
	}

	// A friend opened (or closed) their copy of storage another game keeps: what it holds, to show, or that it is closed.
	void ServerRun::handleViewStorage(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!options.rules.KeepsStorage() || !allowEvent(a_player)) {
			return;
		}
		const auto view = Protocol::DecodeStorageView(a_data);
		if (!view) {
			return;
		}
		if (!view->open) {
			storage.Close(a_player.id, view->container);
			return;
		}
		// Contents are up to ~8 KB: a few a second at most (their game asks again only once an answer has come). One past
		// that is answered closed, as their game can't be left waiting with its menu open.
		if (!budgetOf(a_player).storageViews.Take(Clock::now()) || !storageViewsAll.Take(Clock::now())) {
			storage.Close(a_player.id, view->container);
			if (budgetOf(a_player).storageRefusals.Take(Clock::now())) {
				send(a_player.key, Protocol::Encode(Protocol::StorageRefusal{ view->container, 0, 0, Protocol::STORAGE_NOT_NUMBERED, Protocol::StorageReason::kClosed }), true);
			}
			return;
		}
		// Their game hasn't settled its moves since their world last loaded: no view until it has (see takeContainerChange).
		// (Nor one whose shares are being handed out: the view would show what is on its way to somebody.)
		const bool may = mayUse(a_player, view->container);
		const bool open = may && options.rules.sharedStorage && a_player.storageSettled && !a_player.leavingAt && !pileStopping && !pileReleasing.contains(view->container);
		if (open) {
			settleGifts();
		}
		const auto shown = open ? storage.Open(a_player.id, view->container, static_cast<std::uint32_t>(containerChanges.size())) :
		                         StorageBook::Viewed{ storage.KeeperOf(view->container) ? StorageBook::Viewed::Kind::kClosed : StorageBook::Viewed::Kind::kNotStorage };
		switch (shown.kind) {
		case StorageBook::Viewed::Kind::kShown:
			// Before the contents: their own stash goes into the pile as those are shown, without what the host's copy has already.
			if (pileOn()) {
				Protocol::StorageListing earlier{ view->container, 0, {} };
				for (const auto& [item, count] : storage.Earlier(view->container, containerChanges, pile.UnputOf(a_player.id))) {
					if (earlier.stacks.size() < Protocol::MAX_STORAGE_STACKS && (gearOpen() || !Protocol::IsGearNumber(item))) {
						earlier.stacks.push_back({ item, static_cast<std::int32_t>((std::min<std::int64_t>)(count, Protocol::MAX_ITEM_COUNT)) });
					}
				}
				if (!earlier.stacks.empty()) {
					tellGearOf(a_player, earlier.stacks);
					send(a_player.key, Protocol::Encode(earlier, Protocol::MessageType::kStorageEarlier), true);
				}
			}
			showContents(a_player, shown.contents);
			break;
		case StorageBook::Viewed::Kind::kClosed:
		case StorageBook::Viewed::Kind::kNotStorage:
			send(a_player.key,
				Protocol::Encode(Protocol::StorageRefusal{ view->container, 0, 0, Protocol::STORAGE_NOT_NUMBERED, may ? Protocol::StorageReason::kClosed : Protocol::StorageReason::kNoAccess }), true);
			break;
		case StorageBook::Viewed::Kind::kOwn:
			break;
		}
	}

	// The keeper's game applied a friend's numbered take and its container held less: the friend's game gives back what
	// was missing (its player has an item the session's storage never had).
	void ServerRun::handleStorageShort(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if ((!options.rules.KeepsStorage() && pile.Idle()) || !allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeStorageShort(a_data);
		const auto refusal = report ? storage.Short(a_player.id, *report, containerChanges) : std::nullopt;
		if (!refusal) {
			return;
		}
		const auto held = heldNow(refusal->second.container, refusal->second.item);
		if (const auto mark = pile.MarkOf(report->index); mark && mark->kind == Protocol::PileKind::kBack) {
			// A share out of the pile: its owner is handed what there was, no more (StoragePile::Book::Done reads it here).
			pile.Short(report->index, report->missing, false, held, containerChanges);
			containerChanges[report->index].change.count += report->missing;
			touched();
			log(std::format("server: storage {:08X} held {} fewer of {:08X} than player {}'s share of it (change #{}); they get what there was", refusal->second.container,
				report->missing, refusal->second.item, mark->playerId, report->index));
			return;
		}
		pile.Short(report->index, report->missing, storage.Reversed(report->index), held, containerChanges);
		if (refusal->first == 0) {
			log(std::format("server: storage {:08X} held {} fewer of {:08X} than given up for change #{}", refusal->second.container, report->missing, refusal->second.item,
				report->index));
			return;
		}
		// The friend's change as it was in the end: a catch-up (a load, a rejoin) brings the take of what the container had,
		// so a game that applies it again gives no more than that, and the true copy undoing it (a settle) puts back only
		// that. A change by nobody stays as numbered: no game counts it as its own.
		containerChanges[report->index].change.count += report->missing;
		touched();
		// Undone in the true copy already (their game loaded a save from before it): what the container never gave goes out again.
		std::int32_t owed = 0;
		if (const auto change = storage.Unpay(report->index, report->missing, containerChanges, owed); owed > 0) {
			const bool room = change && !logFull();
			if (room) {
				const auto numbered = numberByNobody(*change);
				pile.Unpaid(report->index, *change, heldNow(change->container, change->item));
				sendNumbered(numbered);
			}
			log(std::format("server: player {}'s take #{} was undone before storage {:08X} was found short of it: {} of the {} put back for it go out again", refusal->first,
				report->index, refusal->second.container, room ? -change->count : 0, owed));
		}
		const auto taker = std::ranges::find_if(players, [&](const auto& a_entry) { return a_entry.second.welcomed && a_entry.second.id == refusal->first; });
		if (taker == players.end()) {
			log(std::format("server: player {} took {} of {:08X} from storage {:08X} that held less (change #{}); they are away: their game is asked to give it back as they return", refusal->first,
				-refusal->second.count, refusal->second.item, refusal->second.container, refusal->second.index));
			return;
		}
		log(std::format("server: player {} took {} of {:08X} from storage {:08X} that held less (change #{}); their game is asked to give it back", refusal->first,
			-refusal->second.count, refusal->second.item, refusal->second.container, refusal->second.index));
		tellGearIn(taker->second, std::span{ containerChanges }.subspan(report->index, 1));  // (not told the take yet while owed the world state)
		send(taker->first, Protocol::Encode(refusal->second), true);
	}

	// A friend's game settles its moves at storage another game keeps, once the world state a load or a rejoin asked for
	// has come (Protocol::StorageSettle). The true copy is put right, never their inventory (a player can always move an
	// item out of their own inventory first, never out of the host's container without the server): each of their
	// numbered moves their world lacks is undone there, and each undone before that their world has after all is done
	// again, as changes by nobody (player 0) that every game applies as another's. What goes into the true copy goes
	// first, so what comes out is held back only by what others took meanwhile. Their moves the session never numbered
	// (lost with the connection) go through late. Until it comes, their views and moves there are refused.
	void ServerRun::handleStorageSettle(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed || !options.rules.KeepsStorage() || a_player.storageSettled || a_player.worldStateOwed) {
			return;
		}
		const auto settling = Protocol::DecodeStorageSettle(a_data);
		if (!settling || settling->asked != a_player.worldAsked) {
			return;  // a marker for a world state before their last request: the settle for the last comes after it
		}
		const auto to = (std::min<std::uint32_t>)(settling->next, static_cast<std::uint32_t>(containerChanges.size()));
		const auto from = (std::min)(settling->lacksFrom, to);
		std::set<std::uint32_t> lacking;
		for (const auto index : settling->lacking) {
			if (index >= from && index < to) {
				lacking.insert(index);
			}
		}
		std::vector<std::pair<std::uint32_t, bool>> work;  // (index, their world has it)
		for (const auto index : lacking) {
			work.push_back({ index, false });
		}
		for (const auto index : storage.ReversedOf(a_player.id, from, to)) {
			if (!lacking.contains(index)) {
				work.push_back({ index, true });
			}
		}
		// Into the true copy first (a take undone, a put done again), then out of it.
		const auto adds = [&](const std::pair<std::uint32_t, bool>& a_work) { return (containerChanges[a_work.first].change.count < 0) != a_work.second; };
		std::ranges::stable_partition(work, adds);
		std::size_t undone = 0;
		std::size_t redone = 0;
		// Each change is counted against the settler's own share of the log, like their moves: undoing and doing again
		// their moves between two saves can't fill the table for everyone. All of it goes, or none: a settle cut part way
		// could put back a take's items and leave the matching put's in, in two worlds at once. Past their share (or a full
		// log) they stay unsettled (no view, no move at storage others keep) until a later settle, with room, puts it right.
		std::size_t planned = 0;
		for (const auto& [index, has] : work) {
			planned += storage.Settle(a_player.id, index, has, containerChanges, false) ? 1 : 0;
		}
		// What their world owes the one pile of the stash it has in there (StoragePile::Book::Debt).
		std::map<StoragePile::Book::Key, std::int32_t> debts;
		for (const auto& key : pile.DebtsOf(a_player.id)) {
			debts[key] = 0;
		}
		bool unnamed = false;
		for (const auto& told : settling->debts) {
			if (!gearOn() || !Protocol::IsGearNumber(told.item)) {
				debts[{ told.container, told.item }] = told.count;
			} else if (Protocol::OwnGearNumber(told.item) > a_player.gearNames.Size()) {
				// Never named: whose debt it is can't be known. Left out, a gun their world has again would stay in the pile too, or
				// go back into it. So nothing of this settle is done, and the next one (a load, a rejoin) puts it right.
				unnamed = true;
				refusedOnce(a_player, "settle with a weapon or armor it never named", std::format("a debt of {} of {:08X} at {:08X}", told.count, told.item, told.container));
			} else if (const auto item = sessionGear(a_player, told.item); item != 0) {
				// (Two of their numbers may be one of the session's.)
				auto& owed = debts[{ told.container, item }];
				owed = (std::min)(owed + told.count, Protocol::MAX_ITEM_COUNT);
			}
			// Named, but it got no number: left out, as nothing is owed. What this friend ever put into the pile is in the table, and a
			// name finds it there also when they may add no more.
		}
		for (const auto& [key, owed] : debts) {
			planned += pile.DebtDiffers(a_player.id, key.first, key.second, owed) ? 1 : 0;
		}
		const bool shared = a_player.local || planned == 0 ||
		                    (containersAuthored[a_player.id] + planned <= options.maxContainerChangesPerPlayer &&
								budgetOf(a_player).added[kContainers] + planned <= options.maxContainerChangesPerPlayer);
		const bool cut = unnamed || !shared || (planned != 0 && logFull(planned));
		if (cut) {
			work.clear();
			debts.clear();
		}
		constexpr std::size_t kShortfallLinesPerSettle = 8;
		std::size_t           shortfalls = 0;
		for (const auto& [index, has] : work) {
			// What the move calls for before the true copy's own count caps it. Nothing for a move already undone (or not the
			// settler's own to undo here): the true copy does nothing for it, and that is no shortfall.
			const auto wanted = storage.Settle(a_player.id, index, has, containerChanges, false);
			// The one pile: a put undone is paid by the shares it became or was used from, and only what they pay comes out.
			const auto move = containerChanges[index].change;
			const bool shares = pile.Knows(move.container);
			if (shares && wanted && move.count > 0 && !has) {
				// Handed back to them already (HandedOver): called back from their stash first, or they had it twice.
				const auto back = (std::min<std::int64_t>)(move.count, pile.HandedOver(a_player.id, move.container, move.item));
				if (back > 0 && !logFull(2)) {
					const Protocol::ContainerChange recall{ move.container, move.item, static_cast<std::int32_t>(back) };
					const auto                      called = numberByNobody(recall);
					pile.Merged(called, a_player.id, recall, heldNow(recall.container, recall.item));
					sendNumbered(called);
				}
			}
			const auto paid = shares && wanted && move.count > 0 && !has ? std::optional{ pile.PutUndone(a_player.id, index, move, -static_cast<std::int64_t>(wanted->count)) } : std::nullopt;
			const auto change = storage.Settle(a_player.id, index, has, containerChanges, true, paid);
			// A settle may hold thousands of moves (MAX_STORAGE_LACKING): the first few get a line each, the rest are counted.
			if (wanted && wanted->count < 0 && (change ? change->count : 0) > wanted->count && ++shortfalls <= kShortfallLinesPerSettle) {
				log(std::format("server: storage {:08X} held {} fewer of {:08X} than {} player {}'s move #{} needed to take out; only what it held went", containerChanges[index].change.container,
					(change ? change->count : 0) - wanted->count, containerChanges[index].change.item, has ? "doing again" : "undoing", a_player.id, index));
			}
			if (!change) {
				continue;
			}
			if (!a_player.local) {
				++containersAuthored[a_player.id];
				++budgetOf(a_player).added[kContainers];
			}
			const auto numbered = numberByNobody(*change);
			if (shares) {
				const auto now = heldNow(change->container, change->item);
				if (move.count > 0 && has) {
					pile.PutRedone(a_player.id, index, move, change->count);
				} else if (move.count < 0 && !has) {
					pile.TakeUndone(a_player.id, index, move, change->count);
				} else if (move.count < 0) {
					pileLog();
					pile.Moved(a_player.id, *change, index, now);
				}
				pile.Fitted(*change, now);
			}
			++(has ? redone : undone);
			sendNumbered(numbered);
		}
		const auto firstDebt = containerChanges.size();
		for (const auto& [key, owed] : debts) {
			std::int64_t unpaid = 0;
			const auto   count = pile.Debt(a_player.id, key.first, key.second, owed, unpaid);
			pileDebt(a_player.id, key.first, key.second, count, unpaid);
		}
		sendNumbered(firstDebt);
		if (shortfalls > kShortfallLinesPerSettle) {
			log(std::format("server: and {} more of player {}'s moves found storage holding less than they needed to take out", shortfalls - kShortfallLinesPerSettle,
				a_player.id));
		}
		a_player.storageSettled = !cut;
		storageShutDue = true;
		if (cut) {
			if (!unnamed) {
				log(std::format("server: player {}'s storage moves can't all be put right ({} changes, past their share of the container table or a full one); "
								"none is made, and storage others keep stays closed to them until a later settle can",
					a_player.id, planned));
			}
			// Their game thinks it settled (one settle a catch-up): it is told, once, so its player is too and not left to
			// find every shared chest closed one by one.
			send(a_player.key, Protocol::Encode(Protocol::StorageRefusal{ 0, 0, 0, Protocol::STORAGE_NOT_NUMBERED, Protocol::StorageReason::kClosed }), true);
		}
		if (undone + redone != 0) {
			storageUndone += undone + redone;
			log(std::format("server: storage undid {} and did again {} of player {}'s moves for their loaded world ({} this run)", undone, redone, a_player.id, storageUndone));
		}
		if (!settling->late.empty()) {
			log(std::format("server: player {}'s game sends {} storage moves the session never numbered", a_player.id, settling->late.size()));
		}
		for (const auto& change : settling->late) {
			takeContainerChange(a_player, change, true);
		}
	}

	// A friend's own stash at a container goes into the one pile, all of it at once: each item is numbered as a change by nobody,
	// marked as theirs. What can't go in is refused, and their game puts it back into their own copy.
	void ServerRun::handleReportStash(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed) {
			return;
		}
		const auto report = Protocol::DecodeStashReport(a_data);
		if (!report) {
			return;
		}
		std::map<Protocol::StashReason, std::vector<Protocol::StorageStack>> refused;
		const auto keeper = storage.KeeperOf(report->container);
		// (Past their event budget it is refused, never dropped: the stash left their copy already.)
		if (!allowEvent(a_player) || !pileOn() || !mayUse(a_player, report->container) || a_player.local || !keeper || *keeper == a_player.id || !a_player.storageSettled || a_player.leavingAt || pileStopping ||
			pileReleasing.contains(report->container) || !storage.Fresh(report->container) || !pile.Knows(report->container) ||
			!std::ranges::contains(storage.Viewers(report->container), a_player.id)) {
			refused[mayUse(a_player, report->container) ? Protocol::StashReason::kClosed : Protocol::StashReason::kNoAccess] = report->stacks;
		} else {
			const auto first = containerChanges.size();
			for (const auto& stack : report->stacks) {
				// A weapon or armor by the session's number from here on. A refusal names the stack as they did: their game puts it back
				// by that. (Two of their numbers may be one of the session's: each stack goes in, or back, on its own.)
				const auto item = gearOn() && Protocol::IsGearNumber(stack.item) ? sessionGear(a_player, stack.item) : stack.item;
				if (item == 0 || !canHold(*keeper, item) || !storage.HasPlace(report->container, item)) {
					refused[Protocol::StashReason::kCantHold].push_back(stack);
					continue;
				}
				pileLog();
				if (!pile.MayMerge(a_player.id, report->container, item)) {
					refused[Protocol::StashReason::kPileFull].push_back(stack);
					continue;
				}
				const Protocol::ContainerChange change{ report->container, item, stack.count };
				const auto                      index = numberByNobody(change);
				pile.Merged(index, a_player.id, change, heldNow(change.container, change.item));
				// What their world owed and nobody could pay for comes out of it first.
				if (pile.Owes(a_player.id, change.container, change.item) != 0 && !logFull()) {
					std::int64_t unpaid = 0;
					const auto   paid = pile.Debt(a_player.id, change.container, change.item, unpaid);
					pileDebt(a_player.id, change.container, change.item, paid, unpaid);
				}
				++pileMerged;
			}
			if (containerChanges.size() != first) {
				saveRequested = true;  // the things are in nobody's own copy from here on
				sendNumbered(first);
				log(std::format("server: player {} put their stash into storage {:08X}: {} stacks", a_player.id, report->container, containerChanges.size() - first));
			}
		}
		for (const auto& [reason, stacks] : refused) {
			send(a_player.key, Protocol::Encode(Protocol::StashRefusal{ report->container, reason, stacks }), true);
		}
		if (refused.contains(Protocol::StashReason::kPileFull)) {
			if (!std::exchange(a_player.pileFullTold, true)) {
				log(std::format("server: the shared pile takes no more of player {}'s things: it may use {} of the session's {} container changes; they stay their own", a_player.id,
					maxWorldEntries / 3, maxWorldEntries));
			}
			if (!std::exchange(pileFullToldHost, true)) {
				for (const auto& [key, other] : players) {
					if (other.welcomed && other.local) {
						send(key, Protocol::Encode(Protocol::StashRefusal{ report->container, Protocol::StashReason::kPileFull, {} }), true);
					}
				}
			}
		}
	}

	// The host's game has the numbered changes up to there in its world: the shares those took out of the true copy are handed over.
	// What it found missing came before this, on the same link (handleStorageShort).
	void ServerRun::handlePileDone(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed || !a_player.local) {
			return;
		}
		const auto done = Protocol::DecodePileDone(a_data);
		if (!done || done->before > containerChanges.size()) {
			return;
		}
		pileDone = done->before;
		pileWaiting = done->waiting;
		const auto first = containerChanges.size();
		const auto shares = pile.Done(pileDone, containerChanges, pileWaiting);
		for (const auto& share : shares) {
			// (Its place in the log was kept: StoragePile::Book::Reserved.)
			pile.Given(numberByNobody({ share.container, share.item, 0 }), share);
			++pileGiven;
			std::int64_t unpaid = 0;  // their world pays what it owes with it first
			const auto   back = pile.Debt(share.player, share.container, share.item, unpaid);
			pileDebt(share.player, share.container, share.item, back, unpaid);
		}
		if (containerChanges.size() != first) {
			saveRequested = true;
			sendNumbered(first);
		}
		// Once told, a round that came to nothing leaves the log.
		for (const auto& share : shares) {
			for (const auto index : pile.Folded(share, containerChanges)) {
				containerChanges[index] = Protocol::Blank(index);
				++blankChanges;
			}
		}
		touched();
	}

	// Shares out of the true copy, each one numbered change; sendNumbered tells the games. The host's own is a change of theirs, a friend's
	// one by nobody, handed over once the host's game has done it (handlePileDone). What can't go now stays for the next look.
	void ServerRun::sharesOut(const std::vector<StoragePile::Book::Share>& a_shares)
	{
		const auto host = std::ranges::find_if(players, [](const auto& a_entry) { return a_entry.second.welcomed && a_entry.second.local; });
		const bool hostHere = host != players.end() && !host->second.worldStateOwed && host->second.waitingHello.empty();
		for (const auto& share : a_shares) {
			// (With the rule off nobody lists the container, nor one given back since the host loaded a save in which it isn't
			// theirs: what the host's world lacks of it, it says. Room for a friend's is kept: StoragePile::Book::Reserved.)
			const bool theirOwn = hostHere && share.player == host->second.id;
			if (!hostHere || (theirOwn ? logFull() : changesUsed() >= maxWorldEntries) || pile.Lacks(share.container, share.item) ||
				(options.rules.KeepsStorage() && !storage.Fresh(share.container) && !pileReleasing.contains(share.container))) {
				continue;
			}
			const Protocol::ContainerChange change{ share.container, share.item, -static_cast<std::int32_t>((std::min<std::int64_t>)(share.count, Protocol::MAX_ITEM_COUNT)) };
			const auto                      index = numberByNobody(change);
			if (theirOwn) {
				containerChanges[index].playerId = share.player;
			}
			pile.Out(index, share.player, change, heldNow(change.container, change.item));
		}
	}

	// Every tick: shares go out of the pile, to a friend who leaves, to everyone here when the rule is off or the host stops the
	// session, and to everyone, here or away, from a container the host's game gives back. Each goes in two numbered changes: out of the
	// true copy here, and over to its owner once the host's game has done that (handlePileDone). Who left is let go once theirs is
	// out and the host's game has done all their takes: one it finds short is still theirs to give back.
	void ServerRun::pileWork(Clock::time_point a_now)
	{
		putBackTaken();
		if (handOutAsked.exchange(false) && !pileStopping) {
			pileStopping = a_now;
			for (auto& [key, player] : players) {
				if (player.welcomed) {
					closeOwnViews(player);
					if (!player.local && !player.leavingAt) {
						player.leavingAt = a_now;
					}
				}
			}
		}
		if (giftsWait && (!saveRetry.Failing() || saveRetry.Due(a_now))) {
			settleGifts();
		}
		handOutShut(a_now);
		const bool gearHome = pileOn() && gearKept && !gearOpen();  // friends' weapons and armor, with the rest staying
		const bool leaving = std::ranges::any_of(players, [](const auto& a_entry) { return a_entry.second.leavingAt && !a_entry.second.goodbyeSaid; });
		if (!leaving && pileReleasing.empty()) {
			// (A stop closes every link at once and drops what is still on its way: each friend's game says its goodbye back first.)
			const bool unheard = pileStopping && a_now - *pileStopping < options.pileLeaveLimit + GOODBYE_HEARD_WITHIN &&
			                     std::ranges::any_of(players, [](const auto& a_entry) { return a_entry.second.goodbyeSaid && !a_entry.second.goodbyeHeard; });
			if (pileStopping && !handedOut && !unheard) {
				saveRequested = true;
				handedOut = true;  // (what is an absent friend's waits in the session)
			}
			if ((pileOn() && !gearHome) || pile.Idle()) {
				return;
			}
		}
		const auto first = containerChanges.size();
		for (auto& [key, player] : players) {
			if (player.welcomed && !player.local && player.storageSettled && !player.worldStateOwed && player.waitingHello.empty() && (player.leavingAt || !pileOn() || gearHome)) {
				auto shares = pile.SharesOf(player.id);
				if (!player.leavingAt && pileOn()) {
					std::erase_if(shares, [](const auto& a_share) { return !Protocol::IsGearNumber(a_share.item); });
				}
				sharesOut(shares);
			}
		}
		for (const auto& [container, since] : pileReleasing) {
			sharesOut(pile.SharesOf(0, container));
		}
		sendNumbered(first);

		for (auto& [key, player] : players) {
			if (!player.welcomed || !player.leavingAt || player.goodbyeSaid) {
				continue;
			}
			const auto all = [&] {
				if (!pile.SharesOf(player.id).empty() || pile.Pending(player.id, 0, containerChanges) != 0) {
					return false;
				}
				if (!pileKept()) {
					return true;
				}
				if (!player.storageSettled || player.worldStateOwed ||
					std::ranges::any_of(pileWaiting, [&](std::uint32_t a_index) { return a_index < containerChanges.size() && containerChanges[a_index].playerId == player.id; })) {
					return false;
				}
				for (std::size_t i = pileDone; i < containerChanges.size(); ++i) {
					const auto& change = containerChanges[i];
					if (change.playerId == player.id && change.change.count < 0 && storage.KeeperOf(change.change.container)) {
						return false;
					}
				}
				return true;
			}();
			if (!all && a_now - *player.leavingAt < options.pileLeaveLimit) {
				continue;
			}
			player.goodbyeSaid = true;
			send(key, Protocol::Encode(Protocol::Goodbye{ all }), true);
			log(all ? std::format("server: player {} leaves with their share of the host's storage handed out", player.id) :
			          std::format("server: player {} leaves before their share of the host's storage was all handed out; the rest waits for them in the session", player.id));
			saveRequested = true;
		}
		for (auto it = pileReleasing.begin(); it != pileReleasing.end();) {
			const bool all = pile.SharesOf(0, it->first).empty() && pile.Pending(0, it->first, containerChanges) == 0;
			if (!all && a_now - it->second < options.pileLeaveLimit) {
				++it;
				continue;
			}
			if (!all) {
				log(std::format("server: storage {:08X} is given back with friends' shares still in it: they stay in the host's container", it->first));
			}
			const auto container = it->first;
			it = pileReleasing.erase(it);
			pile.Forget(container);
			if (const auto keeper = storage.KeeperOf(container)) {
				releaseStorage(*keeper, container);
			}
		}
	}

	// Shared storage goes on or off as the session runs (the host's menu, the dev channel), before the games are told: a_rules, still
	// the old ones, takes it. Off, friends' views close, a move at one still on its way is refused, and each friend here is handed
	// their share (pileWork); the session goes on keeping storage (SessionRules::storageKept). True when it keeps storage only from
	// here on, and storageBegins is to follow once the games were told.
	bool ServerRun::turnStorage(Protocol::SessionRules& a_rules, bool a_on)
	{
		const bool begins = !a_rules.KeepsStorage();
		if (!a_on) {
			for (const auto& [key, player] : players) {
				if (player.welcomed) {
					closeOwnViews(player);
				}
			}
		}
		a_rules.sharedStorage = a_on;
		a_rules.storageKept = true;
		log(std::format("server: shared storage {} as the session runs", a_on ? "on" : "off"));
		return begins;
	}

	// Weapons and armor go into shared storage as the session runs (the host's menu, the dev channel), before the games are told.
	// Friends' views close: no game is shown a gun before it takes part.
	void ServerRun::openGear()
	{
		for (const auto& [key, player] : players) {
			if (player.welcomed) {
				closeOwnViews(player);
			}
		}
		log("server: weapons and armor are in shared storage from here on");
	}

	// A welcome's storage part for everyone here: the owner table and the bench links, then the catch-up marker their game settles its
	// moves against (handleStorageSettle), as after a hello's world state.
	void ServerRun::storageBegins()
	{
		for (auto& [key, player] : players) {
			if (!player.welcomed) {
				continue;
			}
			player.storageSettled = false;
			sendStorageOwners(storage.Owners(), key);
			for (const auto& [bench, links] : benchLinks) {
				send(key, Protocol::Encode(Protocol::BenchLinks{ bench, links }, Protocol::MessageType::kBenchLinks), true);
			}
			if (!player.worldStateOwed) {
				sendCaughtUp(player);  // owed: it goes with the world state they are owed
			}
		}
	}
}
