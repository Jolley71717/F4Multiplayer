#pragma once

#include "Protocol.h"
#include "game/DropBook.h"
#include "game/GiftBook.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

// Giving a friend beside us an item directly, our game's half (Trade; the server's is common/DropStore.h). Our player puts
// what they give into a container of our own, in the game's own container window (Trades.cpp). As the window closes,
// everything in it goes back into their inventory first, and only then is each stack that can be given reported
// (kReportTrade): so whatever ends the window (a save, a load, a door, a lost link), no item is ever left in a container
// that is about to go. The server's offer takes the item out of the inventory (kPlaced) or finds it gone (kKept), and the
// friend's game takes it (kTake) and gets it once it is granted. What a friend's game hasn't taken waits; its giver can
// take it back. Our world's record (Drops') settles everything after a lost link or a load.
//
// Kept free of the game so it can be tested (tests/TradeBookTests.cpp). Main thread only.
namespace TradeBook
{
	using Clock = std::chrono::steady_clock;
	using Class = GiftBook::Class;  // what tells items of a base apart
	using Place = GiftBook::Place;

	inline constexpr auto        SAY_AFTER = std::chrono::milliseconds(700);  // what comes in one go is said in one line
	inline constexpr auto        WAITS_AFTER = std::chrono::seconds(15);      // a friend's game hasn't taken it for this long: said once
	inline constexpr std::size_t MAX_PENDING = 512;                           // stacks reported and not answered

	// One stack of an inventory: the item as the wire carries it (its count the stack's), and whether it may be given.
	struct Stack
	{
		Protocol::DroppedItem item;
		std::int64_t          count = 0;
		bool                  givable = false;
		bool                  equipped = false;
	};

	inline Class ClassOf(const Protocol::DroppedItem& a_item)
	{
		Class out{ .base = a_item.base, .name = std::string(Protocol::Utf8Prefix(a_item.name, Protocol::MAX_ITEM_NAME_LENGTH)), .health = GiftBook::Percent(a_item.health) };
		for (const auto& mod : a_item.mods) {
			out.mods.push_back(mod.mod);
		}
		std::ranges::sort(out.mods);
		return out;
	}

	enum class Notice : std::uint8_t
	{
		kGave,      // the friend has it
		kReceived,  // from the friend
		kNotGiven,  // it stays with our player (a quest item, a key, a mod only our game has; the friend gone or too far)
		kWaits,     // the friend's game hasn't taken it yet
		kBack,      // our player has it back
	};

	class Engine
	{
	public:
		virtual ~Engine() = default;

		// The window on a new, empty container of ours, with the friend's name on it. False when it can't be opened now.
		virtual bool Open(std::uint32_t a_friend) = 0;
		// What our container holds; nothing when there is none.
		virtual std::vector<Stack> Holds() = 0;
		// Everything in our container into our player's inventory, the items as they are, and the container gone. False when
		// something is still in it: it stays then, and is asked again.
		virtual bool Return() = 0;
		// Our player's stacks of a_base, in the engine's order.
		virtual std::vector<Stack> Carried(std::uint32_t a_base) = 0;
		// a_count out of our player's stack a_stack of a_base (its place in Carried).
		virtual bool Remove(std::uint32_t a_base, std::uint32_t a_stack, std::int32_t a_count) = 0;
		// The whole of a_item (its count) into our player's inventory.
		virtual bool Add(const Protocol::DroppedItem& a_item) = 0;
		// Our game can make the item: its base, one that can be given, and every mod on it.
		virtual bool Placeable(const Protocol::DroppedItem& a_item) = 0;
		// Our player's world is there to put things into (no load under way).
		virtual bool Ready() = 0;
		// The friend is in the session and on their feet, and so is our player.
		virtual bool Beside(std::uint32_t a_friend) = 0;
		virtual std::optional<Place> Here() = 0;
		virtual void Send(std::vector<std::uint8_t> a_packet) = 0;
		// a_n stacks went so with a_friend; a_item is the first.
		virtual void Notify(Notice a_notice, std::uint32_t a_friend, const Protocol::DroppedItem& a_item, std::size_t a_n) = 0;
		virtual std::uint64_t     NewNonce() = 0;
		virtual Clock::time_point Now() = 0;

		// Our world's record of the session's transfers (Drops').
		virtual void Made(std::uint64_t a_nonce) = 0;
		virtual bool HasMade(std::uint64_t a_nonce) = 0;
		virtual void Took(std::uint32_t a_dropId) = 0;
		virtual bool HasTaken(std::uint32_t a_dropId) = 0;
	};

	struct Stats
	{
		std::uint32_t opened = 0;
		std::uint32_t reported = 0;
		std::uint32_t notGivable = 0;
		std::uint32_t refused = 0;      // the server kept none
		std::uint32_t placed = 0;       // out of our player's inventory on the server's offer
		std::uint32_t kept = 0;         // gone from it by then
		std::uint32_t lateOffers = 0;   // offers we no longer waited for (after a load): the item never left
		std::uint32_t gave = 0;
		std::uint32_t received = 0;
		std::uint32_t back = 0;
		std::uint32_t giveFailed = 0;   // granted, but it couldn't be put in our player's inventory: it waits again
		std::uint32_t unplaceable = 0;  // given to us, and our game can't make it: it waits for its giver to take it back
		std::uint32_t returnWaits = 0;  // the container couldn't be emptied at once
	};

	class Client
	{
	public:
		explicit Client(Engine& a_engine) :
			engine(a_engine)
		{}

		// ---- the session ---------------------------------------------------------------------------------------

		// Welcomed as a_localId (again, after a lost link): what waits is told to us anew, after our record.
		void Welcome(std::uint32_t a_localId)
		{
			Forget();
			waiting.clear();
			localId = a_localId;
		}

		// The session ended, or our link went.
		void Reset()
		{
			Close(false);
			Forget();
			waiting.clear();
			said.clear();
			localId = 0;
		}

		// A save was loaded: our world is the save's, and its record, sent after this, settles what was under way. What waits
		// in the session waits on.
		void GameLoaded()
		{
			open.reset();
			returning = false;  // the container went with the world before
			Forget();
		}

		// ---- the window ----------------------------------------------------------------------------------------

		bool Open(std::uint32_t a_friend)
		{
			if (localId == 0 || a_friend == localId || open || returning || !engine.Ready() || !engine.Beside(a_friend) || !engine.Open(a_friend)) {
				return false;
			}
			open = a_friend;
			++stats.opened;
			return true;
		}

		[[nodiscard]] std::optional<std::uint32_t> With() const { return open; }

		// The window closed (a_give), or must (before a save or a load, a door, a fast travel, our player killed, the link
		// gone): what it holds goes back into our player's inventory, and only then is given. Nothing is given while
		// something is still in it.
		void Close(bool a_give)
		{
			if (!open) {
				return;
			}
			const auto friendId = *std::exchange(open, std::nullopt);
			const auto held = a_give ? engine.Holds() : std::vector<Stack>{};
			if (!engine.Return()) {
				returning = true;
				++stats.returnWaits;
				return;
			}
			if (!a_give || localId == 0) {
				return;
			}
			const bool beside = engine.Beside(friendId);
			const auto here = engine.Here();
			for (const auto& stack : held) {
				if (stack.count <= 0) {
					continue;
				}
				if (!stack.givable || !beside || !here) {
					++stats.notGivable;
					Say(Notice::kNotGiven, friendId, Counted(stack.item, stack.count));
					continue;
				}
				for (auto left = stack.count; left > 0;) {
					const auto n = (std::min)(left, std::int64_t{ Protocol::MAX_DROP_COUNT });
					left -= n;
					Report(friendId, Counted(stack.item, n), *here);
				}
			}
		}

		// A container that wouldn't empty is asked again: each frame, and at once before a save, a load or a move of our player.
		// True when nothing is left in it.
		bool Settle()
		{
			if (returning && engine.Return()) {
				returning = false;
			}
			return !returning;
		}

		void Frame()
		{
			Settle();
			if (localId == 0) {
				return;
			}
			const auto now = engine.Now();
			if (engine.Ready()) {
				for (auto& [id, entry] : waiting) {
					if (entry.drop.receiverId == localId && !entry.failed && !claims.contains(id)) {
						if (!engine.Placeable(entry.drop)) {
							entry.failed = true;  // its giver sees it waiting, and can take it back
							++stats.unplaceable;
							continue;
						}
						Claim(id);
					}
				}
			}
			for (auto& [id, entry] : waiting) {
				if (entry.drop.ownerId == localId && entry.since && now - *entry.since >= WAITS_AFTER) {
					entry.since.reset();
					Say(Notice::kWaits, entry.drop.receiverId, entry.drop);
				}
			}
			std::erase_if(said, [&](const auto& a_entry) {
				if (now - a_entry.second.at < SAY_AFTER) {
					return false;
				}
				engine.Notify(a_entry.first.first, a_entry.first.second, a_entry.second.first, a_entry.second.n);
				return true;
			});
		}

		// ---- the server's messages -----------------------------------------------------------------------------

		// kTrade: the offer or the refusal of one of ours, or what waits between us and a friend.
		void Placed(const Protocol::Trade& a_trade)
		{
			auto drop = a_trade.item;
			drop.receiverId = a_trade.receiverId;
			if (localId == 0) {
				return;
			}
			const bool mine = drop.ownerId == localId;
			const auto asked = mine ? pending.find(drop.nonce) : pending.end();
			if (asked != pending.end()) {
				const auto item = std::move(asked->second);
				pending.erase(asked);
				if (drop.dropId == 0) {
					++stats.refused;
					Say(Notice::kNotGiven, item.receiverId, item);
				} else if (TakeOut(item)) {
					engine.Made(drop.nonce);
					Send(drop.dropId, Protocol::DropClaim::kPlaced);
					waiting[drop.dropId] = { .drop = std::move(drop), .since = engine.Now() };
					++stats.placed;
				} else {
					Send(drop.dropId, Protocol::DropClaim::kKept);  // used, sold or dropped since
					++stats.kept;
				}
				return;
			}
			if (drop.dropId == 0 || (!mine && drop.receiverId != localId)) {
				return;
			}
			if (engine.HasTaken(drop.dropId)) {
				// It is in our world already (granted as a load came between): the session hears so, and nothing is given again.
				Send(drop.dropId, Protocol::DropClaim::kTake);
				return;
			}
			if (mine && !engine.HasMade(drop.nonce)) {
				// An offer from before a load: the item never left our world. (For one that waits, the server ignores this, and
				// our record settles it.)
				Send(drop.dropId, Protocol::DropClaim::kKept);
				++stats.lateOffers;
				return;
			}
			const auto id = drop.dropId;
			auto&      entry = waiting[id];
			entry.drop = std::move(drop);
		}

		// kDropGone. False: no trade we know of.
		bool Gone(const Protocol::DropGone& a_gone)
		{
			const auto it = waiting.find(a_gone.dropId);
			const bool claimed = claims.erase(a_gone.dropId) != 0;
			if (it == waiting.end()) {
				return claimed;
			}
			if (a_gone.takerId == localId && localId != 0) {
				if (engine.HasTaken(a_gone.dropId)) {
					waiting.erase(it);
					return true;
				}
				if (!claimed) {
					// Granted to a claim from before a load: this world hasn't it, so our record lays it down again and we are
					// told of it anew.
					waiting.erase(it);
					return true;
				}
				if (!engine.Add(it->second.drop)) {
					it->second.failed = true;  // tried again after the next load or join
					Send(a_gone.dropId, Protocol::DropClaim::kGiveBack);
					++stats.giveFailed;
					return true;
				}
				engine.Took(a_gone.dropId);
				const bool mine = it->second.drop.ownerId == localId;
				++(mine ? stats.back : stats.received);
				Say(mine ? Notice::kBack : Notice::kReceived, mine ? it->second.drop.receiverId : it->second.drop.ownerId, it->second.drop);
			} else if (a_gone.takerId != 0 && it->second.drop.ownerId == localId) {
				++stats.gave;
				Say(Notice::kGave, it->second.drop.receiverId, it->second.drop);
			}
			waiting.erase(it);
			return true;
		}

		// ---- what still waits ------------------------------------------------------------------------------------

		// What our player gave that its friend's game hasn't taken: how many stacks, by friend.
		[[nodiscard]] std::map<std::uint32_t, std::size_t> Waits() const
		{
			std::map<std::uint32_t, std::size_t> out;
			for (const auto& [id, entry] : waiting) {
				if (entry.drop.ownerId == localId && localId != 0) {
					++out[entry.drop.receiverId];
				}
			}
			return out;
		}

		// Our player takes back what still waits for a_friend. Whoever's claim comes first has each thing.
		void TakeBack(std::uint32_t a_friend)
		{
			if (localId == 0 || !engine.Ready()) {
				return;
			}
			for (const auto& [id, entry] : waiting) {
				if (entry.drop.ownerId == localId && entry.drop.receiverId == a_friend && !claims.contains(id)) {
					Claim(id);
				}
			}
		}

		[[nodiscard]] const Stats& Counters() const { return stats; }
		[[nodiscard]] std::size_t  Pending() const { return pending.size(); }
		[[nodiscard]] std::size_t  Waiting() const { return waiting.size(); }
		[[nodiscard]] bool         Returning() const { return returning; }

	private:
		struct Entry
		{
			Protocol::DroppedItem            drop;
			bool                             failed = false;  // our game can't make it, or couldn't put it in
			std::optional<Clock::time_point> since;           // given now: said once if it still waits
		};

		struct Said
		{
			Protocol::DroppedItem first;
			std::size_t           n = 0;
			Clock::time_point     at{};  // the last of them
		};

		static Protocol::DroppedItem Counted(const Protocol::DroppedItem& a_item, std::int64_t a_count)
		{
			auto out = a_item;
			out.count = static_cast<std::int32_t>((std::min)(a_count, std::int64_t{ INT32_MAX }));
			return out;
		}

		void Report(std::uint32_t a_friend, Protocol::DroppedItem a_item, const Place& a_place)
		{
			if (pending.size() >= MAX_PENDING) {
				++stats.refused;
				Say(Notice::kNotGiven, a_friend, a_item);
				return;
			}
			a_item.nonce = engine.NewNonce();
			a_item.receiverId = a_friend;
			a_item.cell = a_place.cell;
			a_item.worldspace = a_place.worldspace;
			a_item.x = a_place.x;
			a_item.y = a_place.y;
			a_item.z = a_place.z;
			engine.Send(Protocol::Encode(Protocol::Trade{ a_friend, a_item }, Protocol::MessageType::kReportTrade));
			pending.emplace(a_item.nonce, std::move(a_item));
			++stats.reported;
		}

		// The item out of our player's inventory: those of its class alone, one not worn first. All of it or nothing.
		bool TakeOut(const Protocol::DroppedItem& a_item)
		{
			const auto   cls = ClassOf(a_item);
			std::int64_t have = 0;
			for (const auto& stack : engine.Carried(a_item.base)) {
				have += ClassOf(stack.item) == cls && stack.givable ? stack.count : 0;
			}
			if (have < a_item.count) {
				return false;
			}
			std::int32_t out = 0;
			while (out < a_item.count) {
				const auto                   stacks = engine.Carried(a_item.base);  // anew: a removal moves the stacks
				std::optional<std::uint32_t> pick;
				for (std::uint32_t i = 0; i < stacks.size(); ++i) {
					if (stacks[i].count > 0 && stacks[i].givable && ClassOf(stacks[i].item) == cls && (!pick || (stacks[*pick].equipped && !stacks[i].equipped))) {
						pick = i;
					}
				}
				const auto n = pick ? static_cast<std::int32_t>((std::min)(stacks[*pick].count, std::int64_t{ a_item.count - out })) : 0;
				if (!pick || !engine.Remove(a_item.base, *pick, n)) {
					if (out > 0) {
						engine.Add(Counted(a_item, out));
					}
					return false;
				}
				out += n;
			}
			return true;
		}

		void Send(std::uint32_t a_dropId, Protocol::DropClaim a_op) { engine.Send(Protocol::Encode(Protocol::ClaimDrop{ a_dropId, a_op })); }

		void Claim(std::uint32_t a_dropId)
		{
			claims.insert(a_dropId);
			Send(a_dropId, Protocol::DropClaim::kTake);
		}

		void Say(Notice a_notice, std::uint32_t a_friend, const Protocol::DroppedItem& a_item)
		{
			auto& line = said[{ a_notice, a_friend }];
			if (line.n++ == 0) {
				line.first = a_item;
			}
			line.at = engine.Now();
		}

		// What was under way in the world or the link before.
		void Forget()
		{
			pending.clear();
			claims.clear();
			for (auto& [id, entry] : waiting) {
				entry.failed = false;
				entry.since.reset();
			}
		}

		Engine&                                          engine;
		std::uint32_t                                    localId = 0;
		std::optional<std::uint32_t>                     open;               // the friend the window is open with
		bool                                             returning = false;  // the window closed, and its container isn't empty yet
		std::map<std::uint64_t, Protocol::DroppedItem>   pending;            // reported, waiting for the offer, by nonce
		std::map<std::uint32_t, Entry>                   waiting;            // between us and a friend, by drop ID
		std::set<std::uint32_t>                          claims;             // our takes waiting for their answer
		std::map<std::pair<Notice, std::uint32_t>, Said> said;
		Stats                                            stats;
	};
}
