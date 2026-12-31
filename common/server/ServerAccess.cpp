#include "server/ServerRun.h"

// Who may use a container of shared storage (common/StorageAccess.h), and what the others are told and handed. The rules are
// specs/tla/README.md's, "who may use a container".

namespace ServerParts
{
	// Whether a player may use a container now. The rules are kept with shared storage off, and for a container nobody keeps, but do
	// nothing there: its things are each player's own then.
	bool ServerRun::mayUse(const Player& a_player, std::uint32_t a_container)
	{
		return !options.rules.sharedStorage || !storage.KeeperOf(a_container) || storageAccess.May(a_container, a_player.helloId);
	}

	// Whether a player's game may be told what is in a container. The one that keeps it always is: the things are in its world, and it
	// does what others do there. Its own player it keeps out by itself.
	bool ServerRun::seesInside(const Player& a_player, std::uint32_t a_container)
	{
		return mayUse(a_player, a_container) || storage.KeeperOf(a_container) == a_player.id;
	}

	// A numbered change that goes to a player with nothing in it but its number (Protocol::Blank), at a container they may not use. Never
	// their own, nor one of the pile's that is about their share: without it their game would never learn that a take was numbered as
	// access went, or that a share is theirs again.
	bool ServerRun::hidesChange(const Player& a_player, const Protocol::IndexedContainerChange& a_change)
	{
		return storageAccess.Any() && a_change.change.container != 0 && !Protocol::IsBuiltHolder(a_change.change) && a_change.playerId != a_player.id &&
		       !seesInside(a_player, a_change.change.container) && pile.Whose(a_change.index) != a_player.id;
	}

	// ... and the marks of those: they say whose things went in or out, and how many.
	void ServerRun::hideMarks(const Player& a_player, std::vector<Protocol::PileMark>& a_marks)
	{
		if (storageAccess.Any()) {
			std::erase_if(a_marks, [&](const Protocol::PileMark& a_mark) { return a_mark.index < containerChanges.size() && hidesChange(a_player, containerChanges[a_mark.index]); });
		}
	}

	// ... and a gift that lies in such a container, but for the giver's own.
	bool ServerRun::hidesGift(const Player& a_player, const Protocol::DroppedItem& a_drop)
	{
		return a_drop.holder != 0 && a_drop.holderBuilder == 0 && a_drop.ownerId != a_player.id && storageAccess.Any() && !seesInside(a_player, a_drop.holder);
	}

	// Who changes a container's rule: the owner it has, else the host.
	bool ServerRun::ownsContainer(const Player& a_player, std::uint32_t a_container)
	{
		return a_player.helloId != 0 && storageAccess.OwnerOf(a_container, a_player.local ? a_player.helloId : 0) == a_player.helloId;
	}

	// How a container's rule stands, for one player: what they may, and only for its owner who else may.
	void ServerRun::tellAccess(const Player& a_player, std::uint32_t a_container)
	{
		const auto                   entry = storageAccess.Find(a_container);
		Protocol::StorageAccessRight right{ a_container, storageAccess.May(a_container, a_player.helloId), ownsContainer(a_player, a_container) };
		if (right.owner && entry) {
			right.rule = entry->mode == StorageAccess::AccessMode::kChosen ? Protocol::AccessRule::kChosen : Protocol::AccessRule::kOwnerOnly;
			for (const auto& [identity, id] : identities) {
				if (std::ranges::binary_search(entry->chosen, identity)) {
					right.chosen.push_back(id);
				}
			}
			std::ranges::sort(right.chosen);
			const auto same = std::ranges::unique(right.chosen);
			right.chosen.erase(same.begin(), same.end());
		}
		send(a_player.key, Protocol::Encode(right), true);
	}

	// A welcome's part of it: every container that isn't everybody's.
	void ServerRun::welcomeAccess(Player& a_player)
	{
		for (const auto& entry : storageAccess.All()) {
			tellAccess(a_player, entry.container);
		}
		a_player.shutFrom = shutFrom(a_player);
	}

	// The containers whose inside a player's game may not be told of now.
	std::set<std::uint32_t> ServerRun::shutFrom(const Player& a_player)
	{
		std::set<std::uint32_t> shut;
		for (const auto& entry : storageAccess.All()) {
			if (!seesInside(a_player, entry.container)) {
				shut.insert(shut.end(), entry.container);
			}
		}
		return shut;
	}

	// After anything that may have shut or opened a container for somebody (its rule, the switch, who keeps it): their view of it closes
	// at once, and the gifts that lie there go from their game, or come back. Their share goes out by itself (handOutShut).
	void ServerRun::accessChanged()
	{
		storageShutLook = {};
		storageShutDue = true;
		for (auto& [key, player] : players) {
			if (!player.welcomed) {
				continue;
			}
			auto       now = shutFrom(player);
			const auto before = std::exchange(player.shutFrom, now);
			if (now == before) {
				continue;
			}
			for (const auto container : now) {
				if (!before.contains(container) && std::ranges::contains(storage.Viewers(container), player.id)) {
					storage.Close(player.id, container);
					send(key, Protocol::Encode(Protocol::StorageRefusal{ container, 0, 0, Protocol::STORAGE_NOT_NUMBERED, Protocol::StorageReason::kNoAccess }), true);
				}
			}
			drops.ForEachGift([&](const Protocol::DroppedItem& a_gift) {
				if (a_gift.ownerId == player.id || now.contains(a_gift.holder) == before.contains(a_gift.holder)) {
					return;
				}
				if (now.contains(a_gift.holder)) {
					send(key, Protocol::Encode(Protocol::DropGone{ a_gift.dropId, 0 }), true);  // no player has it: their copy goes, and nothing else
				} else {
					sendDrop(player, a_gift);
				}
			});
		}
	}

	// A player says who may use a container: the one way it changes. Kept with shared storage off too, and for a container the host's game
	// hasn't listed yet.
	void ServerRun::setStorageAccess(Player& a_player, std::uint32_t a_container, Protocol::AccessRule a_rule, std::span<const Protocol::SetStorageAccess::Change> a_changes)
	{
		if (!ownsContainer(a_player, a_container)) {
			refusedOnce(a_player, "word on who may use a container that isn't theirs", std::format("{:08X}", a_container));
			return;
		}
		std::vector<std::pair<std::uint64_t, bool>> changes;
		for (const auto& change : a_changes) {
			const auto known = std::ranges::find_if(identities, [&](const auto& a_entry) { return a_entry.second == change.playerId; });
			if (known == identities.end()) {
				log(std::format("server: player {} can't be chosen for storage {:08X}: the session keeps no identity of theirs", change.playerId, a_container));
				continue;
			}
			changes.push_back({ known->first, change.chosen });
		}
		struct Told
		{
			const Player* player = nullptr;
			bool          may = false;
		};
		std::vector<Told> before;
		for (const auto& [key, player] : players) {
			if (player.welcomed && !player.kicked) {
				before.push_back({ &player, storageAccess.May(a_container, player.helloId) });
			}
		}
		const bool ruled = storageAccess.Find(a_container) != nullptr;
		const auto mode = a_rule == Protocol::AccessRule::kEveryone ? std::nullopt :
		                                                              std::optional{ a_rule == Protocol::AccessRule::kChosen ? StorageAccess::AccessMode::kChosen : StorageAccess::AccessMode::kOwner };
		const auto done = storageAccess.Change(a_player.helloId, a_player.helloId, a_container, mode, changes);
		if (done != StorageAccess::Set::kSet) {
			if (done == StorageAccess::Set::kFull || done == StorageAccess::Set::kTooMany) {
				log(std::format("server: who may use storage {:08X} stays as it was: {}", a_container,
					done == StorageAccess::Set::kFull ? "too many containers have a rule of their own" : "too many would be chosen for one container"));
			}
			tellAccess(a_player, a_container);  // their game shows it as it stands
			return;
		}
		touched();
		saveRequested = true;
		// Everybody hears of a rule that is new or gone, as a game keeps shut what it was told is; of a change, those it is about.
		const auto entry = storageAccess.Find(a_container);
		for (const auto& [player, may] : before) {
			if (ruled != (entry != nullptr) || may != storageAccess.May(a_container, player->helloId) || player == &a_player) {
				tellAccess(*player, a_container);
			}
		}
		accessChanged();
		log(std::format("server: who may use storage {:08X}: {}", a_container,
			!entry ? std::string{ "everyone" } : entry->mode == StorageAccess::AccessMode::kOwner ? std::string{ "its owner alone" } : std::format("its owner and {} chosen", entry->chosen.size())));
	}

	void ServerRun::handleSetStorageAccess(Player& a_player, std::span<const std::uint8_t> a_data)
	{
		if (!a_player.welcomed || !allowEvent(a_player)) {
			return;
		}
		if (const auto set = Protocol::DecodeSetStorageAccess(a_data)) {
			setStorageAccess(a_player, set->container, set->rule, set->changes);
		}
	}

	// The shares of those here who may not use their container go out, whatever took their access or brought the share there (a restart, a
	// load, the switch). A friend's as if they left (pileWork, handlePileDone); one who is away keeps theirs in it until they are back and
	// settled, as handing over is a change in their world. The host's player's in one change of their own, which their game does in both
	// places: out of its container, into their hands.
	//
	// Every rule is looked at for every player, so only when one of the things that decide it changed since the last look: whose share is
	// how much (the pile counts its changes), who is here and settled, room in the log, and what storageShutDue stands for.
	void ServerRun::handOutShut(Clock::time_point a_now)
	{
		if (!storageAccess.Any() || !pileOn() || a_now < storageShutLook) {
			return;
		}
		storageShutLook = a_now + STORAGE_SHUT_LOOK;
		ShutSeen seen{ .shares = pile.Changes(), .full = logFull(), .noWay = changesUsed() >= maxWorldEntries, .players = {} };
		for (const auto& [key, player] : players) {
			seen.players.push_back({ key, player.helloId, player.welcomed && !player.worldStateOwed && player.waitingHello.empty(), player.storageSettled });
		}
		if (!std::exchange(storageShutDue, false) && seen == storageShutSeen) {
			return;
		}
		storageShutSeen = std::move(seen);
		const auto first = containerChanges.size();
		for (const auto& entry : storageAccess.All()) {
			if (!pile.Knows(entry.container) || pileReleasing.contains(entry.container)) {
				continue;
			}
			for (const auto& [key, player] : players) {
				if (!player.welcomed || player.worldStateOwed || !player.waitingHello.empty() || mayUse(player, entry.container)) {
					continue;
				}
				if (player.local) {
					sharesOut(pile.HostShares(entry.container));
				} else if (player.storageSettled) {
					sharesOut(pile.SharesOf(player.id, entry.container));
				}
			}
		}
		if (containerChanges.size() != first) {
			saveRequested = true;
			sendNumbered(first);
		}
	}
}
