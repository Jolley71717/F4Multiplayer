#pragma once

#include "Protocol.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

// The server's book of items players gave each other by dropping them (Protocol::DroppedItem): what lies in the session
// for anyone to take, and what was taken by whom. The server is what decides who gets an item: a take is granted to the
// first player who asks while it lies there, and to nobody after, so two players pressing Take at once can't both have
// it. Each game only ever takes an item once its grant comes (src/game/Drops.h).
//
// What a game's save holds is the other half: a save from before a player dropped something has it in their inventory
// again, and a save from before they took something lacks it. Each game says what its world holds after its welcome
// and after every load (Protocol::DropRecord), and Reconcile makes the book agree with it: what that world holds
// (an item it took, or its own drop it never swapped out) is that player's, lying nowhere; what the book had them hold
// but their world lacks lies there again. An owner's drop back in their world is kept as theirs, so a later load of a
// save after the drop lays it down again. The one case left is an item two worlds hold, as when someone else took a drop
// and its owner loads a save from before dropping it: both have it then (counted, dupRisk).
//
// Only the saves of one character hold what that character's world gave and took: each record says whose world it is
// (DropRecord::character), and each drop keeps the characters whose worlds it left and went into. A record of another
// character's world (a new character, a coc one from the main menu, another character's save) is no save from before
// those: it lays nothing that character took down again and takes back nothing it gave, so a player who starts over
// doesn't get back what their older character took, while that character's own older save still does. A character not
// known (0: an older build's record, a file from before them) matches any, as before.
//
// A new drop is an offer at first, to its dropper's game alone: it lies there for the others only once that game says it
// has swapped the item it dropped for a copy (Confirm), so nobody can take an item that is still in its dropper's world.
// An offer is never taken or listed, and goes when its dropper picked the item up again (Keep), or leaves (DropOffers): a
// loose drop's then, as its dropper's game gives the item back to its world as it leaves. A gift's (a drop put in a
// container, holder set: src/game/GiftBook.h) waits for its giver's next record instead, and is saved with the session:
// their game gives nothing back on a link that went, so only its record says whether the item left its world. A gift
// whose container goes for everyone (a built piece scrapped) falls loose where it stood (Loosen): the same drop, lying
// loose from then on.
//
// A trade (receiverId set: Protocol::Trade) is a drop given to one player, who stood beside its giver: it goes from one
// inventory into the other and lies on no ground. Only its receiver may take it, or its giver to have it back, and only
// those two are ever told of it. It never makes way for a newer drop, and at a cap it is refused rather than an older drop
// thrown away for it: the item is still in its giver's inventory then. Its offer waits and is saved as a gift's is, for the
// same reason. A receiver who left, died or loaded before taking it finds it waiting; every record settles it as any drop.
//
// A gift that lies in a container of the one pile of shared storage (common/StoragePile.h) is taken in: it is one of that
// container's own things from then on, by a numbered change, and here it is in the pile (IntoPile): lying nowhere, nobody's to
// take, and remembered as a taken one is. A world that turns out to hold it still (its giver's save from before giving it, or
// a save of somebody who took it while it lay) wants it back (Wanted): the server takes one out of the pile for it, once it
// knows what the container holds, and the item is that player's (OutOfPile). Until then it waits, and a later save of theirs
// calls it off. Modelled in specs/tla/GiftIntake.tla.
//
// Kept free of the server's loop so it can be tested; saved with the session (SessionFile).
class DropStore
{
public:
	struct Limits
	{
		std::size_t lying = 4096;                           // items lying in the session at once (1024 up to 0.30)
		std::size_t taken = Protocol::MAX_DROP_RECORD;      // takes remembered (for a taker's reload); the oldest go first
		std::size_t perOwner = 1024;                        // items one player's game may have lying at once (256 up to 0.30, which
		                                                    // a player reached, and their oldest drops then vanished)
		std::size_t piled = 8192;                           // gifts in the pile (SessionFile::MAX_GIFT_MARKS); they count among those remembered too
	};

	enum class Outcome : std::uint8_t
	{
		kAdded,
		kRepeat,     // the same drop reported again (its nonce): the one kept is the answer
		kFull,       // the session has Limits::lying, none of it a loose drop lying there that could make way
		kOwnerFull,  // this player has Limits::perOwner lying, none of it a loose drop lying there that could make way
		kInvalid,    // no nonce
	};

	struct Added
	{
		Outcome                               outcome = Outcome::kInvalid;
		std::optional<Protocol::DroppedItem> drop;     // as kept: kAdded and kRepeat
		std::vector<Protocol::DropGone>      evicted;  // kAdded at a cap: the oldest drops that made way (gone for everyone)
	};

	// What a game's record changed (Reconcile).
	struct Reconciled
	{
		std::vector<Protocol::DropGone>    withdrawn;  // lying no more: in this player's world (takerId 0: their own, back with them)
		std::vector<Protocol::DroppedItem> returned;   // not with their taker: lying there again
		std::vector<Protocol::DroppedItem> confirmed;  // their offers their world swapped out after all: lying there now
		struct GoneTrade
		{
			Protocol::DropGone gone;
			std::uint32_t      ownerId = 0;
			std::uint32_t      receiverId = 0;
		};
		std::vector<GoneTrade>             tradesWithdrawn;  // the same of trades: for their giver and receiver alone to hear
		std::vector<Protocol::DropGone>    unoffered;  // their offers their world still has: gone (for them alone to hear)
		std::size_t                        dupRisk = 0;  // their world holds one someone else holds too
		bool                               changed = false;  // the book changed (to be saved)
	};

	// A gift in the pile: the item it is there, and the numbered change that put it in.
	struct Piled
	{
		Protocol::DroppedItem                  drop;
		std::uint32_t                          container = 0;
		std::uint32_t                          item = 0;
		std::uint32_t                          index = 0;
		std::map<std::uint32_t, std::uint64_t> wanted;  // player -> the character whose world holds it still (not saved: their next record says it again)
	};

	DropStore() = default;
	explicit DropStore(const Limits& a_limits) :
		limits(a_limits)
	{}

	// Whether a record of a_record's character's world speaks for what a_kept's did (see the class).
	[[nodiscard]] static constexpr bool SameCharacter(std::uint64_t a_kept, std::uint64_t a_record)
	{
		return a_kept == 0 || a_record == 0 || a_kept == a_record;
	}

	// a_player's game plays a_character's world now (their last record says so, answered yet or not): their drops and takes
	// from here on are that world's.
	void SetCharacter(std::uint32_t a_player, std::uint64_t a_character) { characters[a_player] = a_character; }

	[[nodiscard]] std::uint64_t CharacterOf(std::uint32_t a_player) const
	{
		const auto it = characters.find(a_player);
		return it == characters.end() ? 0 : it->second;
	}

	// A player's drop (a_item as their game reported it; its ids are set here): an offer to them until they Confirm it.
	Added Add(std::uint32_t a_owner, Protocol::DroppedItem a_item)
	{
		if (a_item.nonce == 0) {
			return {};
		}
		for (const auto* book : { &offers, &lying }) {
			for (const auto& [id, drop] : *book) {
				if (drop.ownerId == a_owner && drop.nonce == a_item.nonce) {
					return { Outcome::kRepeat, drop };
				}
			}
		}
		for (const auto& [id, drop] : taken) {
			if (drop.ownerId == a_owner && drop.nonce == a_item.nonce) {
				return { Outcome::kRepeat, std::nullopt };  // taken already: nothing to answer
			}
		}
		for (const auto& [id, entry] : piled) {
			if (entry.drop.ownerId == a_owner && entry.drop.nonce == a_item.nonce) {
				return { Outcome::kRepeat, std::nullopt };
			}
		}
		// At a cap, the oldest loose drop lying there makes way, gone for everyone: the owner's own at their cap, anyone's
		// at the session's. A player who drops a lot (junk to shed weight) and never picks it up fills their cap in a long
		// playthrough, the drops kept with the session; refusing every drop after that would leave each lying in its
		// dropper's world alone, unseen by the others (GitHub #805). Never an offer (its item is still in its dropper's
		// world, and a game has fewer waiting than the cap: Drops' MAX_PENDING) nor a gift (in a container, Gifts').
		if (a_item.receiverId == a_owner) {
			return {};  // to themselves
		}
		std::vector<Protocol::DropGone> evicted;
		for (;;) {
			const bool ownerFull = LyingOf(a_owner) >= limits.perOwner;
			const bool full = lying.size() + offers.size() >= limits.lying;
			if (!ownerFull && !full) {
				break;
			}
			const auto oldest = a_item.receiverId != 0 ? lying.end() :  // (a trade: refused, nothing thrown away for it)
			                        std::ranges::find_if(lying, [&](const auto& a_entry) { return Loose(a_entry.second) && (!ownerFull || a_entry.second.ownerId == a_owner); });
			if (oldest == lying.end()) {
				return { full ? Outcome::kFull : Outcome::kOwnerFull, std::nullopt, std::move(evicted) };
			}
			evicted.push_back({ oldest->first, 0 });
			lying.erase(oldest);
		}
		a_item.dropId = nextId++;
		a_item.ownerId = a_owner;
		a_item.takerId = 0;
		a_item.ownerCharacter = CharacterOf(a_owner);
		a_item.takerCharacter = 0;
		offers.emplace(a_item.dropId, a_item);
		return { Outcome::kAdded, a_item, std::move(evicted) };
	}

	// a_owner's game swapped the item it dropped for a copy: the offer lies there for anyone now (to be told to the others).
	std::optional<Protocol::DroppedItem> Confirm(std::uint32_t a_owner, std::uint32_t a_dropId)
	{
		const auto it = offers.find(a_dropId);
		if (it == offers.end() || it->second.ownerId != a_owner) {
			return std::nullopt;
		}
		auto drop = std::move(it->second);
		offers.erase(it);
		LieDown(drop);
		return drop;
	}

	// a_owner's player picked the item up again before the offer came: it never lay there.
	bool Keep(std::uint32_t a_owner, std::uint32_t a_dropId)
	{
		const auto it = offers.find(a_dropId);
		if (it == offers.end() || it->second.ownerId != a_owner) {
			return false;
		}
		offers.erase(it);
		return true;
	}

	// a_owner left: their loose drops' offers go (their game gives those items back to its world as it leaves). Their gifts'
	// and trades' offers stay for their next record to settle (Reconcile): their game may have taken the item out of its world before
	// the link went, and gives nothing back.
	std::size_t DropOffers(std::uint32_t a_owner)
	{
		return static_cast<std::size_t>(std::erase_if(offers, [&](const auto& a_entry) { return a_entry.second.ownerId == a_owner && Loose(a_entry.second); }));
	}

	// a_player's game asks to take the item: granted while it lies there, to whoever asks first (never an offer; a trade only
	// to the two it is between).
	std::optional<Protocol::DropGone> Take(std::uint32_t a_player, std::uint32_t a_dropId)
	{
		const auto it = lying.find(a_dropId);
		if (it == lying.end() || a_player == 0 || !MayTake(it->second, a_player)) {
			return std::nullopt;
		}
		auto drop = std::move(it->second);
		lying.erase(it);
		drop.takerId = a_player;
		drop.takerCharacter = CharacterOf(a_player);
		Remember(std::move(drop));
		return Protocol::DropGone{ a_dropId, a_player };
	}

	// a_player's game could not finish a take granted to it: the item lies there again.
	std::optional<Protocol::DroppedItem> GiveBack(std::uint32_t a_player, std::uint32_t a_dropId)
	{
		const auto it = taken.find(a_dropId);
		if (it == taken.end() || it->second.takerId != a_player) {
			return std::nullopt;
		}
		return Lay(it);
	}

	// The ID the next drop gets: every one from it on is reported after now.
	[[nodiscard]] std::uint32_t NextId() const { return nextId; }

	// What a_player's world holds (their game's DropRecord) against the book, in session a_session (see the class). A record
	// that waited its turn was said before the drops from a_saidBefore on (NextId as it came): it says nothing of their
	// offers, which wait on for their game's answer.
	Reconciled Reconcile(std::uint32_t a_player, const Protocol::DropRecord& a_record, std::uint64_t a_session, std::uint32_t a_saidBefore = UINT32_MAX)
	{
		Reconciled out;
		// A record of another session (or none) is of a save from before this one: it holds none of its transfers.
		const bool        ours = a_record.sessionId == a_session && a_session != 0;
		const std::unordered_set<std::uint64_t> made = ours ? std::unordered_set<std::uint64_t>(a_record.made.begin(), a_record.made.end()) : std::unordered_set<std::uint64_t>{};
		const std::unordered_set<std::uint32_t> took = ours ? std::unordered_set<std::uint32_t>(a_record.taken.begin(), a_record.taken.end()) : std::unordered_set<std::uint32_t>{};
		// Whose world it is: their drops and takes from now on are its (see the class).
		const auto character = a_record.character;
		SetCharacter(a_player, character);
		// Whether a drop of theirs (an offer, or one lying) is this world's: one another character of theirs gave isn't.
		const auto ownWorld = [&](const Protocol::DroppedItem& a_drop) { return a_drop.ownerId == a_player && SameCharacter(a_drop.ownerCharacter, character); };
		// Whether the player's world holds the item: one they took, or their own that never left it.
		const auto holds = [&](const Protocol::DroppedItem& a_drop) {
			return took.contains(a_drop.dropId) || (ownWorld(a_drop) && !made.contains(a_drop.nonce));
		};
		// Their offers: one their world swapped out (a confirm lost with a load) lies there now; one it still has goes. One
		// another character's world made waits for that world's record.
		for (auto it = offers.begin(); it != offers.end();) {
			if (!ownWorld(it->second) || it->first >= a_saidBefore) {
				++it;
				continue;
			}
			auto drop = std::move(it->second);
			it = offers.erase(it);
			if (made.contains(drop.nonce)) {
				LieDown(drop);
				out.confirmed.push_back(std::move(drop));
			} else {
				out.unoffered.push_back({ drop.dropId, 0 });
			}
		}
		for (auto it = lying.begin(); it != lying.end();) {
			if (!holds(it->second)) {
				++it;
				continue;
			}
			// In their world, so it lies nowhere: their own is back with them (gone for everyone, no taker), and one they
			// took is theirs (as everyone heard when they took it).
			auto drop = std::move(it->second);
			it = lying.erase(it);
			const bool own = !took.contains(drop.dropId);
			drop.takerId = a_player;
			drop.takerCharacter = character;
			if (const Protocol::DropGone gone{ drop.dropId, own ? 0 : a_player }; drop.receiverId != 0) {
				out.tradesWithdrawn.push_back({ gone, drop.ownerId, drop.receiverId });
			} else {
				out.withdrawn.push_back(gone);
			}
			Remember(std::move(drop));
		}
		for (auto it = taken.begin(); it != taken.end();) {
			const auto& drop = it->second;
			// Not in their world: it lies there again for anyone. Only if this world is the one that took it: another
			// character's of theirs (a new one) never had it, and the one that did still holds it in its saves.
			if (drop.takerId == a_player && SameCharacter(drop.takerCharacter, character) && !holds(drop)) {
				out.returned.push_back(*Lay(it++));
				continue;
			}
			if (drop.takerId != a_player && holds(drop)) {
				++out.dupRisk;  // in their world and in the holder's too
			}
			++it;
		}
		// In the pile: out of it again for a world that holds it (Wanted), unless that player's later save has given it after all.
		for (auto& [id, entry] : piled) {
			if (holds(entry.drop)) {
				entry.wanted[a_player] = character;
				forPile = true;
			} else if (const auto want = entry.wanted.find(a_player); want != entry.wanted.end() && SameCharacter(want->second, character)) {
				entry.wanted.erase(want);
			}
		}
		out.changed = !out.withdrawn.empty() || !out.tradesWithdrawn.empty() || !out.returned.empty() || !out.confirmed.empty();
		return out;
	}

	// ---- the one pile -----------------------------------------------------------------------------------------------------

	// Whether a gift may lie in a container every game has, or one in the pile be wanted back. A look at the whole book that found
	// neither says so (NothingForPile), and from then on it is no until one does.
	[[nodiscard]] bool MayBeForPile() const { return forPile; }
	void               NothingForPile() { forPile = false; }

	// The gifts that lie in containers every game has: a_do is called with each, and must not change the book.
	template <class Do>
	void ForEachGift(Do a_do) const
	{
		for (const auto& [id, drop] : lying) {
			if (IsGift(drop)) {
				a_do(drop);
			}
		}
	}

	[[nodiscard]] bool PileHasRoom() const { return piled.size() < limits.piled; }

	// A gift lying there is in the pile now, as a_item by change a_index. False: it doesn't lie there, or there are too many.
	bool IntoPile(std::uint32_t a_dropId, std::uint32_t a_item, std::uint32_t a_index)
	{
		const auto it = lying.find(a_dropId);
		if (it == lying.end() || it->second.holder == 0 || !PileHasRoom()) {
			return false;
		}
		auto drop = std::move(it->second);
		lying.erase(it);
		const auto container = drop.holder;
		RestorePiled(std::move(drop), container, a_item, a_index);
		return true;
	}

	// ... as the session file has it.
	void RestorePiled(Protocol::DroppedItem a_drop, std::uint32_t a_container, std::uint32_t a_item, std::uint32_t a_index)
	{
		const auto id = a_drop.dropId;
		nextId = (std::max)(nextId, id + 1);
		MakeRoom();
		piled[id] = { std::move(a_drop), a_container, a_item, a_index, {} };
	}

	[[nodiscard]] const std::map<std::uint32_t, Piled>& InPile() const { return piled; }

	// A gift in the pile that somebody's world holds: one is to come out for it (of several, for the first).
	struct Wanted
	{
		std::uint32_t dropId = 0;
		std::uint32_t container = 0;
		std::uint32_t item = 0;
		std::int32_t  count = 0;
		std::uint32_t player = 0;
	};
	[[nodiscard]] std::vector<Wanted> WantedBack() const
	{
		std::vector<Wanted> out;
		for (const auto& [id, entry] : piled) {
			if (!entry.wanted.empty()) {
				out.push_back({ id, entry.container, entry.item, entry.drop.count, entry.wanted.begin()->first });
			}
		}
		return out;
	}

	// It is out of the pile, and a_player's. How many others' worlds hold it too.
	std::size_t OutOfPile(std::uint32_t a_dropId, std::uint32_t a_player)
	{
		const auto it = piled.find(a_dropId);
		if (it == piled.end() || !it->second.wanted.contains(a_player)) {
			return 0;
		}
		auto       drop = std::move(it->second.drop);
		const auto others = it->second.wanted.size() - 1;
		drop.takerId = a_player;
		drop.takerCharacter = it->second.wanted.at(a_player);
		piled.erase(it);
		Remember(std::move(drop));
		return others;
	}

	// How far above its container's place a gift that falls loose lies (Loosen): the container's place is its foot, on the
	// floor, and a loose copy is placed where its drop says.
	static constexpr float LOOSE_LIFT = 10.0f;

	// The container a_holder (with a_builder: a built holder's key as the book keeps it, Protocol::DroppedItem::holderBuilder;
	// 0 for a plugin's reference) is gone for everyone: a piece players built, scrapped or lost from its builder's world, or a
	// piece of the world scrapped. Its gifts fall loose where it stood (a_at: its last place, if known; else the place each
	// gift was given at), a little above its foot, so no item goes with it: those lying there (returned: each is told to
	// every game as a loose drop now, the same drop) and those taken (a give-back lays them loose). Never an offer: its
	// giver's game still waits for it as a gift's, and it is loosened as it is laid (the server's check of each gift laid).
	std::vector<Protocol::DroppedItem> Loosen(std::uint32_t a_holder, std::uint32_t a_builder, const std::optional<std::array<float, 3>>& a_at)
	{
		std::vector<Protocol::DroppedItem> out;
		if (a_holder == 0) {
			return out;
		}
		const auto loosen = [&](Protocol::DroppedItem& a_drop) {
			if (a_drop.holder != a_holder || a_drop.holderBuilder != a_builder) {
				return false;
			}
			if (a_at && Protocol::InWorld((*a_at)[0]) && Protocol::InWorld((*a_at)[1]) && Protocol::InWorld((*a_at)[2])) {
				a_drop.x = (*a_at)[0];
				a_drop.y = (*a_at)[1];
				a_drop.z = (*a_at)[2];
			}
			if (Protocol::InWorld(a_drop.z + LOOSE_LIFT)) {
				a_drop.z += LOOSE_LIFT;
			}
			a_drop.holder = 0;
			a_drop.holderBuilder = 0;
			return true;
		};
		for (auto& [id, drop] : lying) {
			if (loosen(drop)) {
				out.push_back(drop);
			}
		}
		for (auto& [id, drop] : taken) {
			loosen(drop);
		}
		return out;
	}

	// A drop on the ground, anyone's: in no container and given to nobody.
	[[nodiscard]] static bool Loose(const Protocol::DroppedItem& a_drop) { return a_drop.holder == 0 && a_drop.receiverId == 0; }

	// Whether a_player may have this item at all: anyone a drop or a gift, a trade only its receiver and its giver.
	[[nodiscard]] static bool MayTake(const Protocol::DroppedItem& a_drop, std::uint32_t a_player)
	{
		return a_drop.receiverId == 0 || a_drop.receiverId == a_player || a_drop.ownerId == a_player;
	}

	// What waits between a_player and a friend: what was given to them and not taken yet, and what they gave.
	[[nodiscard]] std::vector<Protocol::DroppedItem> TradesOf(std::uint32_t a_player) const
	{
		std::vector<Protocol::DroppedItem> out;
		for (const auto& [id, drop] : lying) {
			if (drop.receiverId != 0 && MayTake(drop, a_player)) {
				out.push_back(drop);
			}
		}
		return out;
	}

	// What lies in the session now for anyone (no trade), in the order it was dropped.
	[[nodiscard]] std::vector<Protocol::DroppedItem> Lying() const
	{
		std::vector<Protocol::DroppedItem> out;
		out.reserve(lying.size());
		for (const auto& [id, drop] : lying) {
			if (drop.receiverId == 0) {
				out.push_back(drop);
			}
		}
		return out;
	}

	// Everything kept, for the session file: what lies there, what was taken (takerId set), the gifts' and trades' offers
	// (takerId Protocol::DROP_OFFERED), and the gifts in the pile (as if they lay there: the file's marks tell them apart).
	[[nodiscard]] std::vector<Protocol::DroppedItem> All() const
	{
		std::vector<Protocol::DroppedItem> out;
		out.reserve(lying.size() + offers.size() + piled.size() + taken.size());
		for (const auto& [id, drop] : lying) {
			out.push_back(drop);
		}
		for (const auto& [id, drop] : offers) {
			if (!Loose(drop)) {
				auto offer = drop;
				offer.takerId = Protocol::DROP_OFFERED;
				out.push_back(std::move(offer));
			}
		}
		for (const auto& [id, entry] : piled) {
			out.push_back(entry.drop);
		}
		for (const auto& [id, drop] : taken) {
			out.push_back(drop);
		}
		return out;
	}

	// An entry of the saved session.
	void Restore(const Protocol::DroppedItem& a_drop)
	{
		if (a_drop.dropId == 0) {
			return;
		}
		nextId = (std::max)(nextId, a_drop.dropId + 1);
		if (a_drop.takerId == Protocol::DROP_OFFERED) {
			// A gift's or a trade's offer: its giver's next record settles it (a loose drop's is never saved).
			if (!Loose(a_drop) && a_drop.ownerId != 0 && lying.size() + offers.size() < limits.lying) {
				auto offer = a_drop;
				offer.takerId = 0;
				offers[offer.dropId] = std::move(offer);
			}
		} else if (a_drop.takerId != 0) {
			Remember(a_drop);
		} else if (lying.size() < limits.lying) {
			LieDown(a_drop);
		}
	}

	[[nodiscard]] const Protocol::DroppedItem* Find(std::uint32_t a_dropId) const
	{
		if (const auto it = lying.find(a_dropId); it != lying.end()) {
			return &it->second;
		}
		return nullptr;
	}

	// An item as it was taken, or none.
	[[nodiscard]] const Protocol::DroppedItem* Taken(std::uint32_t a_dropId) const
	{
		const auto it = taken.find(a_dropId);
		return it == taken.end() ? nullptr : &it->second;
	}

	// Who took it, as a_player may hear it: 0 when nobody is remembered as taking it, or it is a trade between two others.
	[[nodiscard]] std::uint32_t TakerFor(std::uint32_t a_dropId, std::uint32_t a_player) const
	{
		const auto drop = Taken(a_dropId);
		return drop && MayTake(*drop, a_player) ? drop->takerId : 0;
	}

	// Who took it (0: nobody remembered as taking it).
	[[nodiscard]] std::uint32_t TakerOf(std::uint32_t a_dropId) const
	{
		const auto it = taken.find(a_dropId);
		return it == taken.end() ? 0 : it->second.takerId;
	}

	[[nodiscard]] std::size_t LyingCount() const { return lying.size(); }
	[[nodiscard]] std::size_t TakenCount() const { return taken.size(); }
	[[nodiscard]] std::size_t OfferCount() const { return offers.size(); }

	// What a_owner has lying there or offered.
	[[nodiscard]] std::size_t LyingOf(std::uint32_t a_owner) const
	{
		const auto of = [&](const auto& a_entry) { return a_entry.second.ownerId == a_owner; };
		return static_cast<std::size_t>(std::ranges::count_if(lying, of) + std::ranges::count_if(offers, of));
	}

	void Clear()
	{
		offers.clear();
		lying.clear();
		taken.clear();
		piled.clear();
		characters.clear();
		nextId = 1;
		forPile = false;
	}

private:
	using Book = std::map<std::uint32_t, Protocol::DroppedItem>;

	// A taken item lies there again (under its own id: every game's record names it so).
	std::optional<Protocol::DroppedItem> Lay(Book::iterator a_taken)
	{
		auto drop = std::move(a_taken->second);
		taken.erase(a_taken);
		drop.takerId = 0;
		drop.takerCharacter = 0;
		LieDown(drop);
		return drop;
	}

	[[nodiscard]] static bool IsGift(const Protocol::DroppedItem& a_drop) { return a_drop.holder != 0 && a_drop.holderBuilder == 0 && a_drop.receiverId == 0; }

	// The one way into the book of what lies there.
	void LieDown(const Protocol::DroppedItem& a_drop)
	{
		lying[a_drop.dropId] = a_drop;
		forPile = forPile || IsGift(a_drop);
	}

	void Remember(Protocol::DroppedItem a_drop)
	{
		MakeRoom();
		taken[a_drop.dropId] = std::move(a_drop);
	}

	// Room for one more to remember: the oldest goes, taken (its taker's reload no longer brings it back) or in the pile (it stays
	// there, and an old save of its giver's no longer has it taken out). A game's own record is no longer than this, so what it
	// forgot giving isn't taken for something its world never gave.
	void MakeRoom()
	{
		while (taken.size() + piled.size() >= limits.taken && !(taken.empty() && piled.empty())) {
			if (piled.empty() || (!taken.empty() && taken.begin()->first < piled.begin()->first)) {
				taken.erase(taken.begin());
			} else {
				piled.erase(piled.begin());
			}
		}
	}

	Limits        limits;
	Book          offers;  // not confirmed by their dropper yet: lying nowhere
	Book          lying;
	Book          taken;
	std::map<std::uint32_t, Piled> piled;
	std::uint32_t nextId = 1;
	bool          forPile = false;  // MayBeForPile
	std::map<std::uint32_t, std::uint64_t> characters;  // each player's world now (SetCharacter); not saved: every game says it after its welcome
};
