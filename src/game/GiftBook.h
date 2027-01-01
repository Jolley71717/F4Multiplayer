#pragma once

#include "Protocol.h"
#include "game/DropBook.h"
#include "game/LootScope.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Giving items through a container (the host's bContainerGifts, Protocol::SessionRules::containerGifts): a weapon or
// armor our player puts in a container is a gift, a drop whose place is that container (Protocol::DroppedItem::holder).
// Everything the server does for a dropped item it does for a gift (common/DropStore.h): it is offered to its giver's game
// first, lies in the session once that game says the item left its world, is granted to whoever takes it first, and a
// world's record after each welcome and load makes the session agree with it (DropBook::Record, Drops' co-save record).
//
// - Giving (only under the host's rule: off, a container no gift lies in isn't even watched). A put into the container
//   whose menu is open (WorldSync's event, Moved) that left one more of a weapon or armor
//   in it than we knew of is reported, one item at a time (each with a nonce of ours). On the server's offer the item
//   leaves our world: taken out of the container, or, while the menu still shows it, kept there as our copy of the gift,
//   so nothing changes on screen. The record says it left (Made), and kPlaced goes. An item no longer there (our player
//   took it back first), or a container not loaded now, is kept (kKept): it never lay anywhere. Nothing is ever given
//   back on a timeout or a link that went: the server keeps a gift's offer until our next record says whether the item
//   left our world (DropStore::DropOffers).
// - Showing. While our player has a container's menu open, or its quick list (Glance), each gift lying in it shows there as our copy (one item of
//   it, with its mods, condition and name), the giver's own included. A copy goes as the menu closes, as the gift goes,
//   and before every save and load: no save holds one.
// - Taking. Fewer in the container than we knew of, of a class a copy is, that went to our player (their take's event
//   said so, or, the event lost, their count of the class rose), took that copy: it comes out of our player's inventory
//   at once (they have it only once the server says so), and is claimed (kTake, asked again until answered, never settled
//   by a timeout). Granted to us, it goes into our player's inventory and the record says we took it; granted to someone
//   else, nothing needs undoing. So the side our player can't hide an item from (the take we hold back) is the one put
//   right, never an item already in their inventory. A copy gone anywhere else (another mod's script) isn't shown again
//   until a load or a rejoin, and a take back of a class whose put waits for its offer takes that put back (its offer is
//   kept).
// - A reload settles the rest: a friend's save from before their take lacks the item, so it lies there again; ours from
//   before the put has it in the container, so the gift is withdrawn. The one case left is a giver's save from before the
//   put loaded after a friend took it: both have it (counted on the server, dupRisk), as for a dropped item.
//
// A container is named as the session names it (Holder): a plugin's reference by its ID, which every game has, and a
// container a player built by its piece's key (its builder and the builder's own reference ID: BuiltHolders, as the built
// containers' loot names it), which each game maps to its own piece or its copy of a friend's. So a gift lies in the
// builder's chest and in every friend's copy of it, wherever the piece is moved; when the piece goes for everyone (scrapped,
// or lost from its builder's world) the server lays its gifts loose where it stood, and the same drop is Drops' from then on.
//
// Only weapons and armor: the container loot never shares them (LootScope's kWeaponArmor), and where shared storage does, a put is no
// gift (HolderFacts::pileGear), and a listing leaves out our copies of gifts (CopiesAmong). Items of one class (base, mods, name, condition to the percent) are the same thing: a copy
// and our player's own of that class are told apart by count alone. Kept free of the game so it can be tested; Gifts.cpp
// is its engine.
namespace GiftBook
{
	using Clock = std::chrono::steady_clock;

	inline constexpr std::uint32_t PLAYER = Protocol::PLAYER_REF_ID;
	inline constexpr std::size_t   MAX_PUTS = 64;                         // gifts reported and not yet offered
	inline constexpr auto          PUT_FORGET = std::chrono::seconds(60);  // an offer later than this is kept (never lay anywhere)
	inline constexpr std::size_t   MAX_COPIES = 64;                       // copies shown in one container at once
	inline constexpr std::size_t   MAX_CLAIMS = 128;                      // takes waiting for their answer, with the copies shown
	inline constexpr auto          CLAIM_RETRY = std::chrono::seconds(5);
	inline constexpr auto          SIGNAL_KEEP = std::chrono::seconds(1);  // a move's event waits this long for its change

	// A container a gift may be put in: not a workbench (each player's own), a vendor's or a companion's, nor an actor, a
	// power armor frame or anything else made at runtime than a container a player built (Holder: no other game has it).
	constexpr bool GiftPlace(const LootScope::HolderFacts& a_holder)
	{
		return a_holder.kind == LootScope::Holder::kContainer && !a_holder.workshop && !a_holder.vendorChest && !a_holder.companion;
	}

	// What our player puts there is given. Not where the container's own script acts on what is put in it: a weapon rack
	// takes the gun out of itself as the menu closes and hangs it up, and a gift, gone from it by then, left it nothing to
	// hang. A gift an older version laid in one is still shown there, to be taken. Nor where shared storage has the weapons and
	// armor too: it goes into the pile, or stays its player's.
	constexpr bool GivesWhatIsPut(const LootScope::HolderFacts& a_holder)
	{
		return GiftPlace(a_holder) && !a_holder.ownPuts && !a_holder.pileGear;
	}

	constexpr bool GiftKind(LootScope::Item a_kind)
	{
		return a_kind == LootScope::Item::kWeapon || a_kind == LootScope::Item::kArmor;
	}

	// One stack of a weapon or armor in an inventory, as the engine has it.
	struct Stack
	{
		std::uint32_t                  base = 0;
		LootScope::Item                kind = LootScope::Item::kWeapon;
		std::int32_t                   count = 0;
		std::uint16_t                  templateIndex = 0xFFFF;  // StandInGear::NO_TEMPLATE: none named
		std::vector<Protocol::ItemMod> mods;
		float                          health = -1.0f;  // 0..1, or -1: none
		std::string                    name;            // the player's name for it; empty: the game's own
		bool                           quest = false;   // a quest holds on to it (DropBook::QuestHolds)
		bool                           equipped = false;
		bool                           lent = false;    // a copy of a piece a friend lent our player with a frame (FrameLoans): theirs, never given

		bool operator==(const Stack&) const = default;
	};

	// What tells items of a base apart: two of one class are the same thing.
	struct Class
	{
		std::uint32_t              base = 0;
		std::vector<std::uint32_t> mods;  // sorted
		std::string                name;
		std::int16_t               health = -1;  // percent, or -1: none

		auto operator<=>(const Class&) const = default;
		bool operator==(const Class&) const = default;
	};

	inline std::int16_t Percent(float a_health)
	{
		if (!std::isfinite(a_health) || a_health < 0.0f) {
			return -1;
		}
		return static_cast<std::int16_t>(std::lround(std::clamp(a_health, 0.0f, 1.0f) * 100.0f));
	}

	inline Class ClassOf(const Stack& a_stack)
	{
		Class out{ .base = a_stack.base, .name = std::string(Protocol::Utf8Prefix(a_stack.name, Protocol::MAX_ITEM_NAME_LENGTH)), .health = Percent(a_stack.health) };
		for (const auto& mod : a_stack.mods) {
			out.mods.push_back(mod.mod);
		}
		std::ranges::sort(out.mods);
		return out;
	}

	using Counts = std::map<Class, std::int64_t>;

	inline Counts Count(const std::vector<Stack>& a_stacks)
	{
		Counts out;
		for (const auto& stack : a_stacks) {
			if (stack.count > 0) {
				out[ClassOf(stack)] += stack.count;
			}
		}
		return out;
	}

	inline std::int64_t CountOf(const Counts& a_counts, const Class& a_class)
	{
		const auto it = a_counts.find(a_class);
		return it != a_counts.end() ? it->second : 0;
	}

	// The stack (its place in a_stacks) to take one of a_class from: one not worn first.
	inline std::optional<std::uint32_t> Pick(const std::vector<Stack>& a_stacks, const Class& a_class)
	{
		std::optional<std::uint32_t> worn;
		for (std::uint32_t i = 0; i < a_stacks.size(); ++i) {
			if (a_stacks[i].count <= 0 || ClassOf(a_stacks[i]) != a_class) {
				continue;
			}
			if (!a_stacks[i].equipped) {
				return i;
			}
			worn = worn ? worn : std::optional<std::uint32_t>{ i };
		}
		return worn;
	}

	// Whether the item may be given: a weapon or armor every game can have as it is (DropBook::Judge), whose mods the
	// wire carries. Never a copy of a friend's lent power armor piece (Stack::lent): as for a drop (Drops), it stays in our
	// copy of the container, and its owner's game takes theirs out at the return.
	inline bool Givable(const Stack& a_stack)
	{
		if (a_stack.lent) {
			return false;
		}
		DropBook::ItemFacts facts{ .kind = a_stack.kind, .questItem = a_stack.quest, .runtimeBase = (a_stack.base >> 24) == 0xFF, .count = 1 };
		facts.runtimeMod = std::ranges::any_of(a_stack.mods, [](const Protocol::ItemMod& a_mod) { return (a_mod.mod >> 24) == 0xFF; });
		return GiftKind(a_stack.kind) && a_stack.mods.size() <= Protocol::MAX_ITEM_MODS && DropBook::Judge(facts) == DropBook::Givable::kGive;
	}

	// A container as the session names it (Protocol::DroppedItem's holder and holderBuilder): a plugin's reference (builder
	// 0), or a container a player built, by its piece's key (the builder, as the server tells it to us, and the builder's own
	// reference ID): our own piece under our player id.
	struct Holder
	{
		std::uint32_t ref = 0;
		std::uint32_t builder = 0;

		auto operator<=>(const Holder&) const = default;
		bool operator==(const Holder&) const = default;
	};

	// Whether a gift lies in a_holder.
	inline bool In(const Protocol::DroppedItem& a_drop, const Holder& a_holder)
	{
		return a_drop.holder == a_holder.ref && a_drop.holderBuilder == a_holder.builder;
	}

	// The session's name for a container of our game's (a_ref): a plugin's reference by itself; a container a player built by
	// its piece's key (a_built: BuiltHolders' key of our piece, builder 0, or of our copy of a friend's), ours under a_ownId;
	// nothing for anything else made at runtime, or while we have no player id to name our own pieces by.
	constexpr std::optional<Holder> HolderOf(std::uint32_t a_ref, const std::optional<std::pair<std::uint32_t, std::uint32_t>>& a_built, std::uint32_t a_ownId)
	{
		if (Protocol::IsShareableRef(a_ref)) {
			return Holder{ a_ref, 0 };
		}
		if (!Protocol::IsBuiltHolderRef(a_ref) || !a_built || a_built->second == 0 || a_ownId == 0) {
			return std::nullopt;
		}
		if (a_built->first == 0) {
			return a_built->second == a_ref ? std::optional{ Holder{ a_ref, a_ownId } } : std::nullopt;  // our own piece
		}
		if (a_built->first == Protocol::BUILT_ELSEWHERE || !Protocol::IsBuiltHolderRef(a_built->second)) {
			return std::nullopt;
		}
		return Holder{ a_built->second, a_built->first };  // our copy of a friend's piece, by its key
	}

	// Where a container is, for the gift's place.
	struct Place
	{
		std::uint32_t cell = 0;        // interior cell, or 0 outside
		std::uint32_t worldspace = 0;  // or 0 inside
		float         x = 0, y = 0, z = 0;
	};

	// One item of a_stack, put in a_holder at a_place: the gift as reported (the server numbers it).
	inline Protocol::DroppedItem ItemOf(const Stack& a_stack, const Holder& a_holder, const Place& a_place, std::uint64_t a_nonce)
	{
		Protocol::DroppedItem item;
		item.nonce = a_nonce;
		item.base = a_stack.base;
		item.count = 1;
		item.templateIndex = a_stack.templateIndex;
		item.mods = a_stack.mods;
		item.health = a_stack.health >= 0.0f && std::isfinite(a_stack.health) ? std::clamp(a_stack.health, 0.0f, 1.0f) : -1.0f;
		item.name = Protocol::Utf8Prefix(a_stack.name, Protocol::MAX_ITEM_NAME_LENGTH);
		item.cell = a_place.cell;
		item.worldspace = a_place.worldspace;
		item.x = a_place.x;
		item.y = a_place.y;
		item.z = a_place.z;
		item.holder = a_holder.ref;
		item.holderBuilder = a_holder.builder;
		return item;
	}

	enum class Notice : std::uint8_t
	{
		kGiven,       // the first gift of a session lies there: friends can take it, and so can we until they do
		kNotGiven,    // a weapon or armor that can't be given stays in our copy (a quest item, a runtime mod; the session full)
		kTakenFirst,  // a friend took it first: our player has nothing
		kCount,
	};

	// What the rules need of the game: Gifts.cpp in the game, a test's world in the tests. The changes it makes are its own:
	// WorldSync's event watch leaves them out.
	class Engine
	{
	public:
		virtual ~Engine() = default;

		// The weapon and armor stacks a_ref holds (of a_base; 0: of every base), in the engine's order; nothing if a_ref
		// isn't here or its inventory isn't made. PLAYER: our player's.
		virtual std::optional<std::vector<Stack>> Stacks(std::uint32_t a_ref, std::uint32_t a_base) = 0;
		// One item out of a_ref's stack a_stack of a_base (its place as Stacks lists them): whether one went.
		virtual bool Remove(std::uint32_t a_ref, std::uint32_t a_base, std::uint32_t a_stack) = 0;
		// One a_item into a_ref (a container: a copy of a gift; PLAYER: our player's take, granted): whether it went in.
		virtual bool Add(std::uint32_t a_ref, const Protocol::DroppedItem& a_item) = 0;
		virtual LootScope::HolderFacts Holder(std::uint32_t a_ref) = 0;
		// What a_ref is if it is a container a player built (BuiltHolders): our own piece (builder 0, its own ID) or our copy
		// of a friend's (the piece's key: its builder and their ID for it). Nothing for anything else.
		virtual std::optional<std::pair<std::uint32_t, std::uint32_t>> BuiltKey(std::uint32_t) { return std::nullopt; }
		virtual std::optional<Place>   PlaceOf(std::uint32_t a_ref) = 0;
		// Our game has the item's base and every mod on it.
		virtual bool Placeable(const Protocol::DroppedItem& a_item) = 0;
		// What our game's form a_base is: a weapon or an armor, or nothing (neither, or no such form here).
		virtual std::optional<LootScope::Item> KindOf(std::uint32_t a_base) = 0;
		virtual void Send(std::vector<std::uint8_t> a_packet) = 0;
		virtual void Notify(Notice a_notice) = 0;
		// Our player's own gifts asked for (Client::TakeHome) are all answered: a_got of them are in their inventory now.
		virtual void Home([[maybe_unused]] std::size_t a_got) {}
		virtual std::uint64_t     NewNonce() = 0;
		virtual Clock::time_point Now() = 0;

		// Our world's record of the session's transfers (Drops' co-save record: DropBook::Record).
		virtual void Made(std::uint64_t a_nonce) = 0;
		virtual bool HasMade(std::uint64_t a_nonce) = 0;
		virtual void Took(std::uint32_t a_dropId) = 0;
		virtual bool HasTaken(std::uint32_t a_dropId) = 0;
	};

	struct Stats
	{
		std::uint32_t views = 0;        // container menus watched
		std::uint32_t ownPuts = 0;      // container menus whose own script has what is put in them (a weapon rack): nothing given
		std::uint32_t puts = 0;         // weapons and armor our player put in one
		std::uint32_t notGiven = 0;     // of those, not to be given (DropBook::Judge, or no place)
		std::uint32_t overflow = 0;     // not given: MAX_PUTS waited for their offers
		std::uint32_t reported = 0;
		std::uint32_t refused = 0;      // the server kept none (the session full, or the host's rule off)
		std::uint32_t given = 0;        // offers taken out of our world (kPlaced)
		std::uint32_t kept = 0;         // offers whose item was gone from the container (kKept)
		std::uint32_t lateOffers = 0;   // offers of ours we no longer waited for (kKept)
		std::uint32_t shown = 0;        // copies put in a container
		std::uint32_t unplaceable = 0;  // gifts whose copy our game can't make (a base or mod it lacks)
		std::uint32_t notGear = 0;      // gifts that aren't a weapon or armor our game has, nor one a gift may be (a modified game's): never shown
		std::uint32_t addUndone = 0;    // items an add that failed left in an inventory anyway, taken out again
		std::uint32_t copyMissing = 0;  // copies gone from their container but not to our player (not shown again until a load or a rejoin)
		std::uint32_t taken = 0;        // copies our player took (claimed)
		std::uint32_t takenByNpc = 0;   // copies someone else in our game took (a companion told to loot it): claimed, theirs to keep
		std::uint32_t unsignaled = 0;   // of those, seen by their count alone (the move's event never came)
		std::uint32_t unheld = 0;       // of those, not found in their inventory to hold back until the answer
		std::uint32_t received = 0;     // takes granted to us
		std::uint32_t giveFailed = 0;   // granted, but the item couldn't go into our player's inventory (it lies there again)
		std::uint32_t takenFirst = 0;   // our take lost to someone else's
		std::uint32_t givenBack = 0;    // granted to a take our world no longer makes (after a load): lies there again
		std::uint32_t takenBack = 0;    // a take lost that we couldn't hold back: taken out of our player's inventory after all
		std::uint32_t dupRisk = 0;      // ... and not there to take: both have it
		std::uint32_t loosened = 0;     // gifts we knew whose container went for everyone: lying loose now (Drops')
		std::uint32_t strays = 0;       // copies left in a container that went out of memory with them (kept, to be taken out)
		std::uint32_t straysOut = 0;    // of those, taken out once it was back
	};

	// A gift as it reached us may be shown: one weapon or armor of our game's, whose mods are plugins' (a modified game
	// can report anything: the server can't tell a gun from a box of ammo).
	inline bool Receivable(const Protocol::DroppedItem& a_drop, std::optional<LootScope::Item> a_kind)
	{
		return a_kind && GiftKind(*a_kind) && a_drop.count == 1 && Protocol::IsShareableRef(a_drop.base) && a_drop.mods.size() <= Protocol::MAX_ITEM_MODS &&
		       std::ranges::none_of(a_drop.mods, [](const Protocol::ItemMod& a_mod) { return (a_mod.mod >> 24) == 0xFF; });
	}

	// Our player's moves between their inventory and a container, as the event watch saw them, until the main thread reads
	// them: summed by container and item, so a Take All of a thousand kinds is a thousand entries and no move is ever left
	// out (Gifts.cpp keeps only the moves at the container our menu shows). Not locked: Gifts.cpp holds its lock.
	class Inbox
	{
	public:
		static constexpr std::size_t MAX_KINDS = 8192;

		// False: MAX_KINDS kinds already wait (never, but for a container of that many kinds), and it is left out.
		bool Add(std::uint32_t a_holder, std::uint32_t a_base, std::int32_t a_count)
		{
			if (a_count == 0) {
				return true;
			}
			auto it = moves.find({ a_holder, a_base });
			if (it == moves.end()) {
				if (moves.size() >= MAX_KINDS) {
					++dropped;
					return false;
				}
				it = moves.emplace(std::pair{ a_holder, a_base }, Sums{}).first;
			}
			(a_count > 0 ? it->second.puts : it->second.takes) += a_count > 0 ? std::int64_t{ a_count } : -std::int64_t{ a_count };
			return true;
		}

		// Each container's and item's puts (+) and takes (-) to a_to(holder, base, count), and the inbox is empty again.
		template <class F>
		void Drain(F&& a_to)
		{
			constexpr std::int64_t MAX = INT32_MAX;
			for (const auto& [key, sums] : std::exchange(moves, {})) {
				if (sums.puts > 0) {
					a_to(key.first, key.second, static_cast<std::int32_t>((std::min)(sums.puts, MAX)));
				}
				if (sums.takes > 0) {
					a_to(key.first, key.second, -static_cast<std::int32_t>((std::min)(sums.takes, MAX)));
				}
			}
		}

		void                        Clear() { moves.clear(); }
		[[nodiscard]] std::size_t   Size() const { return moves.size(); }
		std::uint32_t               TakeDropped() { return std::exchange(dropped, 0); }

	private:
		struct Sums
		{
			std::int64_t puts = 0;
			std::int64_t takes = 0;
		};
		std::map<std::pair<std::uint32_t, std::uint32_t>, Sums> moves;
		std::uint32_t                                           dropped = 0;
	};

	class Client
	{
	public:
		explicit Client(Engine& a_engine) :
			engine(a_engine)
		{}

		// We were welcomed as a_localId; a_rule: the host's bContainerGifts (our puts are gifts).
		void Welcome(std::uint32_t a_localId, bool a_rule)
		{
			localId = a_localId;
			rule = a_rule;
			said.fill(false);
		}

		[[nodiscard]] bool Rule() const { return rule && localId != 0; }

		// The session's name for a_ref (HolderOf).
		[[nodiscard]] std::optional<Holder> SessionHolder(std::uint32_t a_ref) const
		{
			if (Protocol::IsShareableRef(a_ref)) {
				return Holder{ a_ref, 0 };
			}
			return HolderOf(a_ref, Protocol::IsBuiltHolderRef(a_ref) ? engine.BuiltKey(a_ref) : std::nullopt, localId);
		}

		// A weapon or armor our player puts in a_ref is given (the host's rule on, and a gift's place the session can name).
		[[nodiscard]] bool Gives(std::uint32_t a_ref) const { return Rule() && SessionHolder(a_ref) && GivesWhatIsPut(engine.Holder(a_ref)); }

		// ---- the engine's events --------------------------------------------------------------------------------

		// Our player moved a_count of a_base between their inventory and a_holder (+: put in, -: taken out).
		void Moved(std::uint32_t a_holder, std::uint32_t a_base, std::int32_t a_count)
		{
			if (!view || view->holder != a_holder || a_count == 0) {
				return;
			}
			auto& signal = view->signals[a_base];
			(a_count > 0 ? signal.puts : signal.takes) += a_count > 0 ? a_count : -static_cast<std::int64_t>(a_count);
			signal.at = engine.Now();
		}

		// Someone or something else in our game, not our player, took a_count of a_base out of a_holder: a companion told to loot
		// it, say, as play goes on under a quick list. The item is real, and in their hands.
		void MovedAway(std::uint32_t a_holder, std::uint32_t a_base, std::int32_t a_count)
		{
			if (!view || view->holder != a_holder || a_count <= 0) {
				return;
			}
			auto& signal = view->signals[a_base];
			signal.away += a_count;
			signal.at = engine.Now();
		}

		// The container menu shows a_holder.
		void Open(std::uint32_t a_holder)
		{
			if (view && view->holder == a_holder) {
				return;
			}
			Close();
			TakeOutStrays();  // before anything in it counts as its own
			const auto at = localId != 0 ? SessionHolder(a_holder) : std::nullopt;
			if (!at) {
				return;
			}
			// The host's rule off, or a container whose script acts on what is put in it: nothing put in it is given, so one no
			// gift lies in isn't watched (it costs nothing).
			const auto facts = engine.Holder(a_holder);
			const bool gives = Rule() && GivesWhatIsPut(facts);
			if (Rule() && GiftPlace(facts) && facts.ownPuts) {
				++stats.ownPuts;
			}
			if (!gives && std::ranges::none_of(lying, [&](const auto& a_entry) { return In(a_entry.second, *at); })) {
				return;
			}
			if (!GiftPlace(facts)) {
				return;
			}
			const auto stacks = engine.Stacks(a_holder, 0);
			if (!stacks) {
				return;
			}
			view = View{ .holder = a_holder, .at = *at, .gives = gives, .real = Count(*stacks) };
			++stats.views;
			ShowCopies();
			NoteCarried();
		}

		// The quick list shows a_holder (our player only looks at it): viewed as the menu's is, but only where a gift lies, so
		// a look at any other container reads no inventory. One whose own script has what is put in it (a weapon rack) shows its
		// gifts in the menu only: each look would run that script again. True: it is viewed.
		bool Glance(std::uint32_t a_holder)
		{
			if (view && view->holder == a_holder) {
				return true;
			}
			if (lying.empty()) {
				return false;
			}
			const auto at = localId != 0 ? SessionHolder(a_holder) : std::nullopt;
			if (!at || std::ranges::none_of(lying, [&](const auto& a_entry) { return In(a_entry.second, *at); }) || engine.Holder(a_holder).ownPuts) {
				return false;
			}
			Open(a_holder);
			return view && view->holder == a_holder;
		}

		// Whether a gift of that kind has to do with a_holder now: a copy of one lies there, our player's take of one from there isn't
		// answered, or copies went out of memory with it.
		[[nodiscard]] bool Touches(std::uint32_t a_holder, const Class& a_class) const
		{
			if (std::ranges::any_of(strays, [&](const Stray& a_stray) { return a_stray.holder == a_holder && a_stray.cls == a_class; })) {
				return true;
			}
			if (!view || view->holder != a_holder) {
				return false;
			}
			return std::ranges::any_of(view->copies, [&](const auto& a_copy) { return a_copy.second == a_class; }) ||
			       std::ranges::any_of(claims, [&](const auto& a_claim) { return a_claim.second.cls == a_class; });
		}

		// Our copies of gifts among a_stacks, all of a_holder's as read now: the class of each. None: it can't be told which are
		// copies yet (our view hasn't seen the last change there, or copies went out of memory with the container).
		[[nodiscard]] std::optional<std::vector<Class>> CopiesAmong(std::uint32_t a_holder, const std::vector<Stack>& a_stacks) const
		{
			if (std::ranges::contains(strays, a_holder, &Stray::holder)) {
				return std::nullopt;
			}
			std::vector<Class> out;
			if (!view || view->holder != a_holder) {
				return out;
			}
			Counts known;
			for (const auto& [id, cls] : view->copies) {
				++known[cls];
				out.push_back(cls);
			}
			const auto have = Count(a_stacks);
			for (const auto& [cls, n] : known) {
				if (CountOf(have, cls) != n + CountOf(view->real, cls)) {
					return std::nullopt;
				}
			}
			return out;
		}

		// How many of a_class there are our copies among a_stacks, all of that base a_holder has. None: it can't be told now, for that
		// class; what isn't known of another doesn't matter here.
		[[nodiscard]] std::optional<std::int64_t> CopiesOf(std::uint32_t a_holder, const Class& a_class, const std::vector<Stack>& a_stacks) const
		{
			if (std::ranges::any_of(strays, [&](const Stray& a_stray) { return a_stray.holder == a_holder && a_stray.cls == a_class; })) {
				return std::nullopt;
			}
			if (!view || view->holder != a_holder) {
				return 0;
			}
			const auto copies = std::ranges::count_if(view->copies, [&](const auto& a_copy) { return a_copy.second == a_class; });
			if (copies != 0 && CountOf(Count(a_stacks), a_class) != copies + CountOf(view->real, a_class)) {
				return std::nullopt;
			}
			return copies;
		}

		// The menu closed (or a save or a load is about to be made, or the session ends): our copies leave the container.
		void Close()
		{
			if (!view) {
				return;
			}
			Sync();
			const bool here = engine.Stacks(view->holder, 0).has_value();
			if (!here) {
				// It went out of memory under the view (our player travelled as they looked): what they took is told by the moves alone.
				const auto now = engine.Now();
				for (const auto& [id, cls] : std::map{ view->copies }) {
					const auto signal = view->signals.find(cls.base);
					if (signal == view->signals.end()) {
						continue;
					}
					if (signal->second.takes > 0) {
						--signal->second.takes;
						Taken(id, cls, now);
					} else if (signal->second.away > 0) {
						--signal->second.away;
						Taken(id, cls, now, true);
					}
				}
			}
			for (const auto& [id, cls] : view->copies) {
				if (!here) {
					strays.push_back({ view->holder, cls, CountOf(view->real, cls) });
					++stats.strays;
				} else if (!TakeOut(view->holder, cls)) {
					++stats.copyMissing;
				}
			}
			view.reset();
		}

		// Every frame while welcomed.
		void Frame()
		{
			const auto now = engine.Now();
			std::erase_if(puts, [&](const Put& a_put) { return now - a_put.at > PUT_FORGET; });
			for (auto& [id, claim] : claims) {
				if (now - claim.sent >= CLAIM_RETRY) {
					Claim(id, Protocol::DropClaim::kTake);  // asked again: only the server's answer settles it
					claim.sent = now;
				}
			}
			if (!strays.empty() && !view) {
				TakeOutStrays();
			}
			AskHome();
			if (view) {
				Sync();
				ShowCopies();
				NoteCarried();
			}
		}

		// The gifts our player gave that still lie somewhere and that our game can hold: what TakeHome asks for.
		[[nodiscard]] std::vector<std::uint32_t> Own()
		{
			std::vector<std::uint32_t> out;
			for (const auto& [id, drop] : lying) {
				if (localId != 0 && drop.ownerId == localId && !claims.contains(id) && engine.Placeable(drop) && Receivable(drop, engine.KindOf(drop.base))) {
					out.push_back(id);
				}
			}
			return out;
		}

		// Our player wants back what they gave, wherever it lies: each is claimed as a take from its container is, and comes
		// into their inventory on the server's grant alone, so one a friend has first is the friend's. No more at once than
		// can wait for an answer; the rest follow from Frame.
		void TakeHome()
		{
			for (const auto id : Own()) {
				homeward.insert(id);
				homing = true;
			}
			AskHome();
		}

		// ---- the server's messages ----------------------------------------------------------------------------

		// A gift lies in the session (or, to us alone, the offer of one of ours). One with no holder is a loose drop's (Drops'),
		// or a gift we knew whose container went for everyone, lying loose now: it leaves our view, and is Drops' from then on
		// but while our take of it waits for its answer (that claim settles it). False: the drop is Drops' to handle.
		bool Placed(const Protocol::DroppedItem& a_drop)
		{
			if (a_drop.holder == 0) {
				if (a_drop.dropId != 0 && lying.contains(a_drop.dropId)) {
					RemoveCopy(a_drop.dropId);  // our player's take of it just now, if any, is claimed first
					lying.erase(a_drop.dropId);
					++stats.loosened;
				}
				return a_drop.dropId != 0 && claims.contains(a_drop.dropId);
			}
			const bool mine = localId != 0 && a_drop.ownerId == localId;
			if (mine && view) {
				// What our player did since the last frame first: a take back of a put's class in the same tick as its
				// offer takes that put back (CancelPuts), before the offer is matched to it.
				Sync();
			}
			const auto put = mine ? std::ranges::find_if(puts, [&](const Put& a_put) { return a_put.item.nonce == a_drop.nonce; }) : puts.end();
			if (a_drop.dropId == 0) {
				// Not kept by the server: the item stays in our copy of the container, ours alone.
				if (put != puts.end()) {
					const bool cancelled = put->cancelled;
					puts.erase(put);
					if (!cancelled) {
						++stats.refused;
						Say(Notice::kNotGiven);
					}
				}
				return true;
			}
			if (put != puts.end() && put->cancelled) {
				// Our player took one of its class back out before the offer came: it never lay anywhere, and what the
				// container held of that class before stays there (it was never the gift).
				puts.erase(put);
				Claim(a_drop.dropId, Protocol::DropClaim::kKept);
				++stats.kept;
				return true;
			}
			if (put == puts.end()) {
				if (mine && !lying.contains(a_drop.dropId) && !engine.HasMade(a_drop.nonce)) {
					// An offer of ours we no longer wait for (forgotten, or our world loaded since): its item never left our
					// world, so it never lay anywhere. (The server ignores this for a gift that lies there.)
					Claim(a_drop.dropId, Protocol::DropClaim::kKept);
					++stats.lateOffers;
					return true;
				}
				lying[a_drop.dropId] = a_drop;
				return true;
			}
			const auto entry = *put;
			puts.erase(put);
			Swap(entry, a_drop);
			return true;
		}

		// A drop no longer lies anywhere. False: not a gift we know of (Drops' to handle).
		bool Gone(const Protocol::DropGone& a_gone)
		{
			const auto id = a_gone.dropId;
			const auto drop = lying.find(id);
			if (drop == lying.end() && !claims.contains(id) && !(view && view->copies.contains(id))) {
				return false;
			}
			RemoveCopy(id);  // our player's take of it just now, if any, is claimed first
			lying.erase(id);
			GoneFor(id, a_gone.takerId);
			if (view) {
				NoteCarried();  // what a grant or a lost take changed of our player's isn't a take of theirs
			}
			return true;
		}

		// A packet of the server's list of what lies in the session (the gifts in it; the last packet replaces what we knew).
		void List(const Protocol::DropList& a_list)
		{
			for (const auto& drop : a_list.drops) {
				if (drop.holder != 0) {
					listing.push_back(drop);
				}
			}
			if (!a_list.last) {
				return;
			}
			std::map<std::uint32_t, Protocol::DroppedItem> now;
			for (auto& drop : listing) {
				now[drop.dropId] = std::move(drop);
			}
			listing.clear();
			listed = true;
			for (const auto& [id, drop] : lying) {
				if (!now.contains(id)) {
					RemoveCopy(id);
				}
			}
			lying = std::move(now);
		}

		// ---- saves, loads and the session -----------------------------------------------------------------------

		// Before a save or a load: no copy is saved.
		void BeforeSaveOrLoad()
		{
			Close();
			TakeOutStrays();
		}

		// A save was loaded (or a new game started): its world is the save's, and its record says what it holds of the
		// gifts. Our takes waiting for an answer were the world's before (a grant to one now is given back), and our puts
		// waiting for their offer are in the save or not (an offer of one is kept). What lies in the session stays.
		void GameLoaded()
		{
			view.reset();
			claims.clear();
			homeward.clear();
			homeAsked.clear();
			homeGot = 0;
			homing = false;
			puts.clear();
			unplaceable.clear();
			vanished.clear();
			strays.clear();
		}

		// The session ended (or our link went): copies leave the container, and everything but the record is forgotten.
		// Nothing is given back: a take waiting for its answer lies there again after our next record, and a put whose
		// item left our world waits for that record as an offer.
		void Reset()
		{
			Close();
			const auto left = std::move(strays);  // still in our world, session or not
			GameLoaded();
			strays = left;
			lying.clear();
			listing.clear();
			listed = false;
			localId = 0;
			rule = false;
		}

		// ---- what it knows ------------------------------------------------------------------------------------------

		[[nodiscard]] const Stats&                                           Counters() const { return stats; }
		[[nodiscard]] const std::map<std::uint32_t, Protocol::DroppedItem>& Lying() const { return lying; }
		[[nodiscard]] bool                                                   Listed() const { return listed; }  // Lying() is what the server said, whole
		[[nodiscard]] std::uint32_t                                          LocalId() const { return localId; }
		[[nodiscard]] std::optional<std::uint32_t>                           Viewing() const { return view ? std::optional{ view->holder } : std::nullopt; }
		[[nodiscard]] std::size_t                                            Copies() const { return view ? view->copies.size() : 0; }
		[[nodiscard]] bool                                                   Shows(std::uint32_t a_dropId) const { return view && view->copies.contains(a_dropId); }
		[[nodiscard]] std::size_t                                            Claims() const { return claims.size(); }
		[[nodiscard]] bool                                                   Claiming(std::uint32_t a_dropId) const { return claims.contains(a_dropId); }
		[[nodiscard]] std::size_t                                            Puts() const { return puts.size(); }

	private:
		struct Put
		{
			Protocol::DroppedItem item;
			Class                 cls;
			std::uint32_t         holder = 0;
			Clock::time_point     at{};
			bool                  cancelled = false;  // one of its class taken back out before the offer: kept on it
		};

		struct Signal
		{
			std::int64_t      puts = 0;
			std::int64_t      takes = 0;
			std::int64_t      away = 0;  // to someone else than our player (MovedAway)
			Clock::time_point at{};
		};

		struct View
		{
			std::uint32_t                   holder = 0;  // our game's reference
			Holder                          at;          // the session's name for it (the gifts lying in it are In it)
			bool                            gives = false;  // what our player puts in it is given (GivesWhatIsPut, as it was opened)
			Counts                          real;    // what the container holds that isn't our copy of a gift
			std::map<std::uint32_t, Class>  copies;  // drop ID -> the class of our copy of it in the container
			std::map<std::uint32_t, Signal> signals;  // by base: our player's moves not yet seen in the container
			// Our player's items of the bases our copies are, as last seen: a copy gone with no event, while their count of its
			// class rose, went to them (the event lost).
			Counts                          carried;
			std::set<std::uint32_t>         carriedBases;
		};

		struct Stray
		{
			std::uint32_t holder = 0;
			Class         cls;
			std::int64_t  own = 0;  // of its class, the container's own as it went out of memory
		};

		struct TakeClaim
		{
			Protocol::DroppedItem item;
			Class                 cls;
			bool                  held = false;  // the item came out of our player's inventory until the answer
			bool                  npc = false;   // someone else in our game has it: nothing to give our player, or to take from them
			Clock::time_point     sent{};
		};

		// The next of our player's own gifts they want back (TakeHome).
		void AskHome()
		{
			while (!homeward.empty() && claims.size() + (view ? view->copies.size() : 0) < MAX_CLAIMS) {
				const auto id = homeward.extract(homeward.begin()).value();
				RemoveCopy(id);  // shown to them just now: its copy goes, and a take of it, if any, is claimed
				const auto drop = lying.find(id);
				if (drop == lying.end()) {
					continue;  // a friend's by now
				}
				if (!claims.contains(id)) {
					claims[id] = { drop->second, Class{ .base = drop->second.base }, true, false, engine.Now() };
					Claim(id, Protocol::DropClaim::kTake);
				}
				homeAsked.insert(id);
			}
			HomeDone();
		}

		void HomeDone()
		{
			if (homing && homeward.empty() && homeAsked.empty()) {
				homing = false;
				engine.Home(std::exchange(homeGot, 0));
			}
		}

		// One of them is answered. a_got: it is in our player's inventory.
		void HomeAnswered(std::uint32_t a_id, bool a_got)
		{
			if (homeAsked.erase(a_id) == 0) {
				return;
			}
			homeGot += a_got ? 1 : 0;
			HomeDone();
		}

		// Our claim of a gift no longer lying there, answered: granted to a_taker (0: withdrawn).
		void GoneFor(std::uint32_t id, std::uint32_t a_taker)
		{
			const auto received = stats.received;
			Settle(id, a_taker);
			HomeAnswered(id, stats.received != received);
		}

		void Settle(std::uint32_t id, std::uint32_t a_taker)
		{
			const auto claim = claims.find(id);
			if (localId != 0 && a_taker == localId) {
				if (claim != claims.end()) {
					const auto ours = std::move(claim->second);
					claims.erase(claim);
					if (ours.held && !AddOne(PLAYER, ours.item)) {
						Claim(id, Protocol::DropClaim::kGiveBack);  // it couldn't go into our player's inventory: it lies there again
						++stats.giveFailed;
						return;
					}
					engine.Took(id);
					++stats.received;
				} else if (!engine.HasTaken(id)) {
					// Granted to a take we no longer make (from before a load): it lies there again for anyone.
					Claim(id, Protocol::DropClaim::kGiveBack);
					++stats.givenBack;
				}
				return;
			}
			if (claim != claims.end()) {
				const auto lost = std::move(claim->second);
				claims.erase(claim);
				if (lost.npc) {
					++stats.dupRisk;  // another player was first, and our companion has theirs already
				} else if (!lost.held) {
					if (TakeOut(PLAYER, lost.cls)) {
						++stats.takenBack;
					} else {
						++stats.dupRisk;
					}
				}
				if (a_taker != 0 && !lost.npc) {
					++stats.takenFirst;
					engine.Notify(Notice::kTakenFirst);
				}
			}
		}

		void Claim(std::uint32_t a_dropId, Protocol::DropClaim a_op) { engine.Send(Protocol::Encode(Protocol::ClaimDrop{ a_dropId, a_op })); }

		void Say(Notice a_notice)
		{
			if (!std::exchange(said[static_cast<std::size_t>(a_notice)], true)) {
				engine.Notify(a_notice);
			}
		}

		// One item of a_class out of a_ref.
		bool TakeOut(std::uint32_t a_ref, const Class& a_class)
		{
			const auto stacks = engine.Stacks(a_ref, a_class.base);
			const auto pick = stacks ? Pick(*stacks, a_class) : std::nullopt;
			return pick && engine.Remove(a_ref, a_class.base, *pick);
		}

		// Copies left in a container that went out of memory under the view leave it now that it is back.
		void TakeOutStrays()
		{
			std::erase_if(strays, [&](const auto& a_stray) {
				const auto stacks = engine.Stacks(a_stray.holder, a_stray.cls.base);
				if (!stacks) {
					return false;
				}
				// No more there than the container's own: the copy has gone some other way (its cell reset, a script), and what is
				// left is never ours to take.
				if (CountOf(Count(*stacks), a_stray.cls) > a_stray.own && TakeOut(a_stray.holder, a_stray.cls)) {
					++stats.straysOut;
				} else {
					++stats.copyMissing;
				}
				return true;
			});
		}

		// What the container holds now against what we knew: an item more than we knew of that our player put in is a gift;
		// one fewer that went to our player (their take's event said so, or, the event lost, their count of its class rose)
		// is our copy of a gift first (so it is claimed and held back), else their own item. A copy gone anywhere else is
		// never shown again until a load or a rejoin.
		void Sync()
		{
			const auto stacks = engine.Stacks(view->holder, 0);
			if (!stacks) {
				return;
			}
			const auto now = engine.Now();
			const auto have = Count(*stacks);
			Counts     known = view->real;
			std::map<Class, std::vector<std::uint32_t>> copiesOf;
			for (const auto& [id, cls] : view->copies) {
				++known[cls];
				copiesOf[cls].push_back(id);
			}
			std::set<Class> classes;
			for (const auto& [cls, n] : have) {
				classes.insert(cls);
			}
			for (const auto& [cls, n] : known) {
				classes.insert(cls);
			}
			std::map<std::uint32_t, Counts> carriedNow;  // read once a base, before anything is held back
			const auto rise = [&](const Class& a_class) -> std::int64_t {
				if (!view->carriedBases.contains(a_class.base)) {
					return 0;
				}
				auto it = carriedNow.find(a_class.base);
				if (it == carriedNow.end()) {
					const auto mine = engine.Stacks(PLAYER, a_class.base);
					it = carriedNow.emplace(a_class.base, mine ? Count(*mine) : Counts{}).first;
				}
				return (std::max)(std::int64_t{ 0 }, CountOf(it->second, a_class) - CountOf(view->carried, a_class));
			};
			for (const auto& cls : classes) {
				const auto change = CountOf(have, cls) - CountOf(known, cls);
				auto&      signal = view->signals[cls.base];
				if (change > 0) {
					view->real[cls] += change;
					const auto gifts = (std::min)(change, signal.puts);
					signal.puts -= gifts;
					const auto stack = std::ranges::find_if(*stacks, [&](const Stack& a_stack) { return a_stack.count > 0 && ClassOf(a_stack) == cls; });
					for (std::int64_t i = 0; i < gifts && stack != stacks->end(); ++i) {
						NewGift(*stack, cls, now);
					}
				} else if (change < 0) {
					auto        missing = -change;
					const auto  ids = copiesOf[cls];
					const auto  copies = static_cast<std::int64_t>(ids.size());
					// Moves are told by base. Our player and somebody else both taking of one: what our player now carries tells whose
					// this class was, else a companion's could be claimed as our player's.
					const bool  both = signal.takes > 0 && signal.away > 0 && view->carriedBases.contains(cls.base);
					const auto  toPlayer = (std::min)(missing, both ? rise(cls) : (std::max)(signal.takes, rise(cls)));
					const auto  claimed = (std::min)(toPlayer, copies);
					for (std::int64_t i = 0; i < claimed; ++i) {
						if (i >= signal.takes) {
							++stats.unsignaled;
						}
						Taken(ids[static_cast<std::size_t>(i)], cls, now);
					}
					auto&      real = view->real[cls];
					const auto own = (std::min)(toPlayer - claimed, real);
					real -= own;
					CancelPuts(cls, own);
					signal.takes -= (std::min)(signal.takes, claimed + own);
					missing -= claimed + own;
					// Copies someone else took: gifts taken all the same, or the one they carry would lie here still.
					auto       next = claimed;
					const auto away = (std::min)({ missing, signal.away, copies - claimed });
					for (std::int64_t i = 0; i < away; ++i, ++next) {
						Taken(ids[static_cast<std::size_t>(next)], cls, now, true);
					}
					signal.away -= away;
					missing -= away;
					// Copies gone elsewhere (another mod's script; or the event lost and the item changed on the way): they no
					// longer show, and aren't shown again.
					for (auto i = next; missing > 0 && i < copies; ++i, --missing) {
						const auto id = ids[static_cast<std::size_t>(i)];
						view->copies.erase(id);
						vanished.insert(id);
						++stats.copyMissing;
					}
					const auto gone = (std::min)(missing, real);  // our player's own, gone elsewhere
					real -= gone;
					signal.away -= (std::min)(signal.away, gone);
				}
			}
			std::erase_if(view->real, [](const auto& a_entry) { return a_entry.second <= 0; });
			std::erase_if(view->signals, [&](const auto& a_entry) { return now - a_entry.second.at > SIGNAL_KEEP || (a_entry.second.puts <= 0 && a_entry.second.takes <= 0 && a_entry.second.away <= 0); });
			NoteCarried();
		}

		// Our player took a_n of a_class's own items out of the container we view: as many of their puts of that class still
		// waiting for an offer were taken back (their offers are kept), the latest first. What the container held of that
		// class before the put is never given for one.
		void CancelPuts(const Class& a_class, std::int64_t a_n)
		{
			for (auto it = puts.rbegin(); a_n > 0 && it != puts.rend(); ++it) {
				if (!it->cancelled && it->holder == view->holder && it->cls == a_class) {
					it->cancelled = true;
					--a_n;
				}
			}
		}

		// What our player carries of the bases our copies are, for the next Sync.
		void NoteCarried()
		{
			view->carried.clear();
			view->carriedBases.clear();
			for (const auto& [id, cls] : view->copies) {
				if (!view->carriedBases.insert(cls.base).second) {
					continue;
				}
				if (const auto mine = engine.Stacks(PLAYER, cls.base)) {
					for (const auto& [c, n] : Count(*mine)) {
						view->carried[c] = n;
					}
				} else {
					view->carriedBases.erase(cls.base);
				}
			}
		}

		// One a_item into a_ref: the class it is there, or nothing, and then nothing of it is left there (an add that
		// failed after putting something in is undone).
		std::optional<Class> AddOne(std::uint32_t a_ref, const Protocol::DroppedItem& a_item)
		{
			const auto before = engine.Stacks(a_ref, a_item.base);
			if (!before) {
				return std::nullopt;
			}
			const auto         had = Count(*before);
			const bool         added = engine.Add(a_ref, a_item);
			const auto         after = engine.Stacks(a_ref, a_item.base);
			std::vector<Class> grown;
			for (const auto& [cls, n] : after ? Count(*after) : Counts{}) {
				for (auto more = n - CountOf(had, cls); more > 0; --more) {
					grown.push_back(cls);
				}
			}
			if (added && grown.size() == 1) {
				return grown.front();
			}
			for (const auto& cls : grown) {
				if (TakeOut(a_ref, cls)) {
					++stats.addUndone;
				}
			}
			return std::nullopt;
		}

		// Our player put one of a_stack's items in the container we view: reported as a gift, if it may be one.
		void NewGift(const Stack& a_stack, const Class& a_class, Clock::time_point a_now)
		{
			++stats.puts;
			if (!Rule() || !view->gives) {
				return;  // the host's rule is off, or the container's script has it: it stays in our copy of the container
			}
			const auto place = engine.PlaceOf(view->holder);
			if (!Givable(a_stack) || !place) {
				++stats.notGiven;
				Say(Notice::kNotGiven);
				return;
			}
			if (puts.size() >= MAX_PUTS) {
				++stats.overflow;
				return;
			}
			auto item = ItemOf(a_stack, view->at, *place, engine.NewNonce());
			engine.Send(Protocol::Encode(item, Protocol::MessageType::kReportDrop));
			puts.push_back({ std::move(item), a_class, view->holder, a_now });
			++stats.reported;
		}

		// The server's offer of our gift: its item leaves our world now, or never lay anywhere.
		void Swap(const Put& a_put, const Protocol::DroppedItem& a_drop)
		{
			const bool viewing = view && view->holder == a_put.holder;
			if (viewing) {
				Sync();  // what our player did meanwhile (a take of it back, say)
			}
			const auto   stacks = engine.Stacks(a_put.holder, a_put.cls.base);
			std::int64_t shown = 0;
			if (viewing) {
				shown = std::ranges::count(view->copies, a_put.cls, [](const auto& a_entry) { return a_entry.second; });
			}
			const auto there = stacks ? CountOf(Count(*stacks), a_put.cls) - shown : 0;
			bool       out = false;
			if (there >= 1 && viewing && CountOf(view->real, a_put.cls) >= 1) {
				// The menu still shows it: the item itself stays there as our copy of the gift, so nothing moves on screen.
				--view->real[a_put.cls];
				view->copies[a_drop.dropId] = a_put.cls;
				NoteCarried();
				out = true;
			} else if (there >= 1 && !viewing) {
				out = TakeOut(a_put.holder, a_put.cls);
			}
			if (!out) {
				// Our player took it back first (or the container isn't here now): it never lay anywhere.
				Claim(a_drop.dropId, Protocol::DropClaim::kKept);
				++stats.kept;
				return;
			}
			engine.Made(a_drop.nonce);
			Claim(a_drop.dropId, Protocol::DropClaim::kPlaced);
			lying[a_drop.dropId] = a_drop;
			++stats.given;
			Say(Notice::kGiven);
		}

		// Our player took our copy of a gift: held back from their inventory until the server's answer, and claimed.
		// a_npc: someone else in our game did, and keeps it.
		void Taken(std::uint32_t a_dropId, const Class& a_class, Clock::time_point a_now, bool a_npc = false)
		{
			view->copies.erase(a_dropId);
			const bool held = !a_npc && TakeOut(PLAYER, a_class);
			const auto drop = lying.find(a_dropId);
			if (drop == lying.end()) {
				// Never (a copy goes before its gift does): a copy of nothing that lies there is in nobody's inventory.
				++stats.copyMissing;
				return;
			}
			claims[a_dropId] = { drop->second, a_class, held, a_npc, a_now };
			Claim(a_dropId, Protocol::DropClaim::kTake);
			++(a_npc ? stats.takenByNpc : stats.taken);
			if (!held && !a_npc) {
				++stats.unheld;
			}
		}

		// Our copy of a gift that no longer lies there leaves the container (after our player's take of it, if any, is seen).
		void RemoveCopy(std::uint32_t a_dropId)
		{
			if (!view || !view->copies.contains(a_dropId)) {
				return;
			}
			Sync();
			const auto it = view->copies.find(a_dropId);
			if (it == view->copies.end()) {
				return;  // taken just now (claimed) or gone
			}
			if (!TakeOut(view->holder, it->second)) {
				++stats.copyMissing;
			}
			view->copies.erase(it);
		}

		// The gifts lying in the container we view that show no copy yet get one.
		void ShowCopies()
		{
			const auto holder = view->holder;
			for (const auto& [id, drop] : lying) {
				if (!In(drop, view->at) || view->copies.contains(id) || claims.contains(id) || unplaceable.contains(id) || vanished.contains(id)) {
					continue;
				}
				if (view->copies.size() >= MAX_COPIES || view->copies.size() + claims.size() >= MAX_CLAIMS) {
					return;  // every take of a copy can be claimed
				}
				if (!engine.Placeable(drop)) {
					unplaceable.insert(id);
					++stats.unplaceable;
					continue;
				}
				if (!Receivable(drop, engine.KindOf(drop.base))) {
					// Not a weapon or armor (a modified game's report): shown, it would be an item no Sync sees, left in our
					// copy for good.
					unplaceable.insert(id);
					++stats.notGear;
					continue;
				}
				const auto grown = AddOne(holder, drop);
				if (!grown) {
					unplaceable.insert(id);  // it didn't go in (and nothing of it stayed)
					++stats.unplaceable;
					continue;
				}
				view->copies[id] = *grown;
				++stats.shown;
			}
		}

		Engine&                                        engine;
		std::uint32_t                                  localId = 0;
		bool                                           rule = false;
		std::optional<View>                            view;
		std::vector<Put>                               puts;
		std::vector<Stray>                             strays;  // our copies in containers not in memory (TakeOutStrays), by container
		std::map<std::uint32_t, TakeClaim>             claims;
		std::map<std::uint32_t, Protocol::DroppedItem> lying;
		std::vector<Protocol::DroppedItem>             listing;
		bool                                           listed = false;
		std::set<std::uint32_t>                        homeward;   // our player's own gifts they want back, not yet asked for
		std::set<std::uint32_t>                        homeAsked;  // and those waiting for their answer
		std::size_t                                    homeGot = 0;
		bool                                           homing = false;  // TakeHome's answers are awaited
		std::set<std::uint32_t>                        unplaceable;
		// Gifts whose copy went from the container we view, but not to our player (another mod's script, say): not shown here
		// again until a load or a rejoin, so a script that empties the container makes one item of each gift a load or a
		// rejoin, not one a frame.
		std::set<std::uint32_t>                        vanished;
		std::array<bool, static_cast<std::size_t>(Notice::kCount)> said{};
		Stats                                          stats;
	};
}
