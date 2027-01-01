#pragma once

#include "Protocol.h"
#include "game/LootScope.h"
#include "game/RefSet.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// The game-free half of giving items by dropping them (Drops): what may be given, when a dropped item has come to rest,
// the claims our player makes, and what our world holds of the session's transfers (the co-save record the server makes
// the session agree with: common/DropStore.h). Kept free of the game so it can be tested.
namespace DropBook
{
	using Clock = std::chrono::steady_clock;

	// ---- what may be given ---------------------------------------------------------------------------------

	struct ItemFacts
	{
		LootScope::Item kind = LootScope::Item::kOther;
		bool            featured = false;     // the FeaturedItem keyword (Collected)
		bool            questItem = false;    // a quest holds on to it (QuestHolds)
		bool            runtimeBase = false;  // its base form was made at runtime (FF......): no other game has it
		bool            runtimeMod = false;   // one of its mods was (a mod made at runtime, which ModsOn leaves out)
		std::int32_t    count = 0;
	};

	// One quest alias an item fills, as the game has it now (QuestHeld reads it).
	struct QuestLink
	{
		bool known = false;        // its quest and alias could be read
		bool questObject = false;  // the alias makes it a quest item: the game doesn't let the player drop it either
		bool running = false;      // the quest runs
		bool wanted = false;       // an objective that is shown and not done points at the alias
	};

	// Whether the quest holds on to the item, so it isn't given: a quest item, or one its player is being sent after (the
	// session's copy of a given item fills no alias, so the objective would be left with nothing). An alias alone is no
	// reason: many a quest only keeps an eye on the gun it handed out, and the game lets the player drop or sell that one.
	// A link that can't be read holds.
	constexpr bool QuestHolds(const QuestLink& a_link)
	{
		return !a_link.known || a_link.questObject || (a_link.running && a_link.wanted);
	}

	enum class Givable : std::uint8_t
	{
		kGive,
		kNotItem,      // not something an inventory holds
		kPersonal,     // keys, notes, holotapes, books, bobbleheads, magazines: everyone collects their own
		kQuest,
		kNotEverywhere,  // its base or a mod exists in this game only: the friend's copy couldn't be that item
		kTooMany,      // more than one dropped reference holds
	};

	// Whether each player collects their own: a bobblehead or a magazine. Their keyword only makes the game show the item up
	// close, so a gun or a piece of armor can have it too (the Tesla cannon of its Creation), and that is given as any other.
	constexpr bool Collected(LootScope::Item a_kind, bool a_featured)
	{
		return a_featured && a_kind != LootScope::Item::kWeapon && a_kind != LootScope::Item::kArmor;
	}

	constexpr Givable Judge(const ItemFacts& a_item)
	{
		using LootScope::Item;
		if (!LootScope::IsInventory(a_item.kind)) {
			return Givable::kNotItem;
		}
		if (a_item.kind == Item::kKey || a_item.kind == Item::kNote || a_item.kind == Item::kBook || Collected(a_item.kind, a_item.featured)) {
			return Givable::kPersonal;
		}
		if (a_item.questItem) {
			return Givable::kQuest;
		}
		if (a_item.runtimeBase || a_item.runtimeMod) {
			return Givable::kNotEverywhere;
		}
		if (a_item.count < 1 || a_item.count > Protocol::MAX_DROP_COUNT) {
			return Givable::kTooMany;
		}
		return Givable::kGive;
	}

	// A friend's drop, as our game reads its base: placed here only if it is what a drop gives (Judge: an inventory item
	// everyone shares, not one each player collects). A report of anything else (an NPC, a projectile, an explosion, a
	// key, a bobblehead) comes only from a modified game, and is never made here.
	constexpr bool Receivable(LootScope::Item a_kind, bool a_featured)
	{
		return Judge(ItemFacts{ .kind = a_kind, .featured = a_featured, .count = 1 }) == Givable::kGive;
	}

	// ---- when it has come to rest ----------------------------------------------------------------------------

	// A dropped item falls and rolls: it is reported where it comes to rest, so every copy lies where the dropper sees it.
	inline constexpr auto SETTLE_MIN = std::chrono::milliseconds(1500);   // never sooner after the drop
	inline constexpr auto SETTLE_STILL = std::chrono::milliseconds(500);  // and still for this long
	inline constexpr auto SETTLE_MAX = std::chrono::seconds(5);           // reported then, wherever it is
	inline constexpr float SETTLE_MOVE = 2.0f;                            // game units: less is resting

	constexpr bool Settled(Clock::duration a_sinceDrop, Clock::duration a_sinceMoved)
	{
		return a_sinceDrop >= SETTLE_MAX || (a_sinceDrop >= SETTLE_MIN && a_sinceMoved >= SETTLE_STILL);
	}

	// ---- as our player leaves it ------------------------------------------------------------------------------

	// A move of our player (a fast travel, a load door, a coc) clears the cells around them, and an item lying there goes
	// with its cell: the engine keeps its record under the cell and brings it back when the cell loads again, but nothing
	// of ours resolves to it until then. A drop the move caught still settling was found gone and never shared (the rig: a
	// fast travel 166 ms after the drop), and one reported but not answered yet was kept by the answer, its item gone from
	// under us. So as our player leaves (a_leaving: a move about to start, a loading screen up, or the item's cell no longer
	// attached), a drop still waiting is reported at once where it lies, and its item makes way at once, while its cell is
	// still there to take it out of. The server's answer then finds it gone already (Answer).
	//
	// A fresh drop's cell doesn't read as attached in its first frames (the rig: every drop with no move took this path in
	// the frame of the drop, before its 3D was in). So a cell counts as gone only once the drop was seen in it attached
	// (a_cellSeenAttached, at an earlier look); the move itself (a_moving, right before it starts) is the main path.
	enum class LeaveWhy : std::uint8_t
	{
		kNone,           // staying
		kMove,           // a move of our player is about to start (MoveStarting)
		kLoadingScreen,  // a frame sees a loading screen
		kCellGone,       // the drop's cell no longer attached, after it was seen attached
	};

	constexpr LeaveWhy LeaveTrigger(bool a_moving, bool a_loadingScreen, bool a_cellAttached, bool a_cellSeenAttached)
	{
		if (a_moving) {
			return LeaveWhy::kMove;
		}
		if (a_loadingScreen) {
			return LeaveWhy::kLoadingScreen;
		}
		return a_cellSeenAttached && !a_cellAttached ? LeaveWhy::kCellGone : LeaveWhy::kNone;
	}

	constexpr bool Leaving(bool a_moving, bool a_loadingScreen, bool a_cellAttached, bool a_cellSeenAttached)
	{
		return LeaveTrigger(a_moving, a_loadingScreen, a_cellAttached, a_cellSeenAttached) != LeaveWhy::kNone;
	}

	constexpr const char* LeaveName(LeaveWhy a_why)
	{
		switch (a_why) {
		case LeaveWhy::kMove:
			return "a move starts";
		case LeaveWhy::kLoadingScreen:
			return "a loading screen";
		case LeaveWhy::kCellGone:
			return "its cell went";
		case LeaveWhy::kNone:
			break;
		}
		return "staying";
	}

	// Whether a move of our player starts in the engine's call that TextureWait's hook runs in front of. Main::OnIdle calls
	// PositionPlayerJob::Run every frame (the rig: our hook ran every 10 to 25 ms with nobody moving), and its job calls
	// PlayerCharacter::HandlePositionPlayerRequest, which moves the player only when one of the two queued targets is set:
	// queuedTargetLoc (a door, a fast travel, a coc or MoveTo) or queuedFlightLoc (a flight), each read by its isValid
	// (player +940 and +9A0 in 1.11.240: HandlePositionPlayerRequest reads +940 at +E1, and at +124 to +12F goes on to the
	// move's work at +135 only if +940 or +9A0 is set, else jumps past it to +419). Read so before the job starts, a move
	// is about to start only when one is set.
	constexpr bool MoveStarting(bool a_targetQueued, bool a_flightQueued)
	{
		return a_targetQueued || a_flightQueued;
	}

	enum class Settle : std::uint8_t
	{
		kWait,        // still falling or rolling
		kReport,      // at rest: reported, and it makes way on the server's answer
		kReportLeft,  // our player leaves it: reported where it lies, and it makes way now
		kMakeWay,     // reported already, and our player leaves it before the answer: it makes way now
		kAnswer,      // reported (and made way, if our player left it): waiting for the answer
	};

	// A drop of ours that still lies where it was dropped (one found gone before it made way is forgotten: picked up
	// again, scrapped, or unloaded with a cell this missed). a_mayMakeWay: the swap may take its item out of our world
	// (OwnGear's kOwnDrop); if not, a leaving one waits as before, never reported without making way.
	constexpr Settle SettleOf(bool a_reported, bool a_madeWay, bool a_leaving, bool a_mayMakeWay, Clock::duration a_sinceDrop, Clock::duration a_sinceMoved)
	{
		if (a_madeWay || (a_reported && !(a_leaving && a_mayMakeWay))) {
			return Settle::kAnswer;
		}
		if (a_leaving && a_mayMakeWay) {
			return a_reported ? Settle::kMakeWay : Settle::kReportLeft;
		}
		return Settled(a_sinceDrop, a_sinceMoved) ? Settle::kReport : Settle::kWait;
	}

	// The server's answer to our drop's report (kDropPlaced, to us alone at first).
	enum class Answer : std::uint8_t
	{
		kSwap,      // kept: the item lying here makes way for a copy (kPlaced)
		kPlaced,    // kept, and the item made way already as our player left it (kPlaced)
		kKept,      // kept, but the item is gone (picked up again, scrapped): it never lay there for anyone (kKept)
		kRefused,   // not kept (too many lying about): the item stays on our ground, ours alone
		kGiveBack,  // not kept, and the item made way already: it comes back to our world (as an unconfirmed one does)
	};

	// a_lies: the item still lies here and the swap may take it out of our world.
	constexpr Answer AnswerOf(bool a_kept, bool a_madeWay, bool a_lies)
	{
		if (!a_kept) {
			return a_madeWay ? Answer::kGiveBack : Answer::kRefused;
		}
		if (a_madeWay) {
			return Answer::kPlaced;
		}
		return a_lies ? Answer::kSwap : Answer::kKept;
	}

	// ---- which reference our player's item became ----------------------------------------------------------------

	// The engine's event names no reference for some drops, so the item is looked for near our player (Drops' scan). Only
	// when it can only have been a drop: our player's count of that base fell by just what the events said left (a_before:
	// the count a frame before them, if known), and none of it was used up (food eaten, a stim used: an equip event of
	// that base among them). Else the scan could take another item lying near them for ours, and the swap delete it.
	constexpr bool MayScan(std::optional<std::uint32_t> a_before, std::uint32_t a_now, std::int64_t a_left, bool a_used)
	{
		return !a_used && a_before && a_left > 0 && *a_before >= a_now && std::int64_t{ *a_before - a_now } == a_left;
	}

	// An item our player drops mostly becomes a reference made at runtime (0xFF......). One they picked up from where a
	// plugin placed it goes back into the world as that same reference (the engine keeps it with the item), so a drop is
	// not only a new reference: a plugin's reference is our player's item too when it is one they picked up this session
	// and haven't dropped since (a_pickedUp, PlacedPickups), whether the engine's event names it or the scan finds it.
	// Never another plugin's item that lay near them all along, and not one picked up before the session (or before a
	// load): a friend's world never heard of that pickup and still has the item where the plugin placed it, so a copy
	// would be a second one there. The swap (OwnGear::Change::kOwnDrop) takes such a reference only with the same note.
	constexpr bool MayBeOurs(bool a_created, bool a_pickedUp)
	{
		return a_created || a_pickedUp;
	}

	// The items lying near our player before a drop whose event names no reference, so the one that has come since is
	// the drop. Noted as the menu items are dropped from opens (the world stands still behind it). A form ID says nothing of which
	// is newer: the ID of an item picked up goes to the next one dropped (RefSet.h), below that of others lying there.
	class LooseSeen
	{
	public:
		static constexpr std::size_t MAX = 256;

		struct Ref
		{
			std::uint32_t id = 0;
			std::uint32_t handle = 0;
			float         distance = 0;  // from our player
		};

		// The menu opened: what lies there is no drop from it. What was noted before is forgotten.
		void Opened(std::span<const Ref> a_lying)
		{
			seen.Clear();
			for (const auto& ref : a_lying) {
				seen.Add(ref.id, ref.handle);
			}
			noted = true;
		}

		void Closed() { noted = false; }

		[[nodiscard]] bool Noted() const { return noted; }

		// Which of the items lying there (all of the dropped one's base) our player's drop is, as an index: one not seen before,
		// the nearest of several. It is no later drop. Nor are the others when nothing was noted as a menu opened, as they may
		// have lain there all along; else each is another drop, whose own event is still to be looked at.
		[[nodiscard]] std::optional<std::size_t> Pick(std::span<const Ref> a_lying)
		{
			std::optional<std::size_t> found;
			for (std::size_t i = 0; i < a_lying.size(); ++i) {
				if (!seen.Has(a_lying[i].id, a_lying[i].handle) && (!found || a_lying[i].distance < a_lying[*found].distance)) {
					found = i;
				}
			}
			if (seen.Size() + a_lying.size() > MAX) {
				seen.Clear();
			}
			for (std::size_t i = 0; i < a_lying.size(); ++i) {
				if (!noted || i == found) {
					seen.Add(a_lying[i].id, a_lying[i].handle);
				}
			}
			return found;
		}

		void Clear()
		{
			seen.Clear();
			noted = false;
		}

	private:
		RefSet seen;
		bool   noted = false;
	};

	// How the item our player dropped makes way for the session's copy (on the server's offer). A reference made at
	// runtime is deleted and kept out of saves, as every copy is. A plugin's is only disabled, as a friend's pickup does
	// it: its record is the plugin's, and deleted or left out of the save, the next load would put it back where the
	// plugin placed it, a second item.
	enum class MakeWay : std::uint8_t
	{
		kDelete,
		kDisable,
	};

	constexpr MakeWay HowItMakesWay(bool a_created)
	{
		return a_created ? MakeWay::kDelete : MakeWay::kDisable;
	}

	// Plugin references our player picked up from the world and hasn't dropped since (as far as we saw): the ones the scan
	// may take for an item they dropped (MayBeOurs). The oldest is forgotten past MAX.
	class PlacedPickups
	{
	public:
		static constexpr std::size_t MAX = 256;

		void PickedUp(std::uint32_t a_ref)
		{
			if (a_ref == 0 || (a_ref >> 24) == 0xFF) {
				return;  // a reference made at runtime needs no note
			}
			std::erase(order, a_ref);
			order.push_back(a_ref);
			if (order.size() > MAX) {
				order.erase(order.begin());
			}
		}

		void Dropped(std::uint32_t a_ref) { std::erase(order, a_ref); }

		[[nodiscard]] bool Has(std::uint32_t a_ref) const { return a_ref != 0 && std::ranges::find(order, a_ref) != order.end(); }
		[[nodiscard]] std::size_t Size() const { return order.size(); }
		void Clear() { order.clear(); }

	private:
		std::vector<std::uint32_t> order;  // oldest first
	};

	// ---- a take being finished --------------------------------------------------------------------------------

	enum class TakeState : std::uint8_t
	{
		kTaken,    // our copy left the world in our player's own pickup, or left it and their count of its base rose by the drop's count
		kWaiting,  // not yet (the engine's pickup may take a frame or two): checked again, then tried again
	};

	// Our player's take of a granted drop of a_count: a_before the count of its base when it began, a_now the count now,
	// a_copyInWorld whether our copy still lies loose, a_pickedUp whether it left the world inside our player's own pickup
	// of it (Drops' Activate or PickUpObject: the engine's pickup runs there and then, so the copy went into their
	// inventory). Picked up so, it is taken whatever the count says: items of that base may leave the inventory in the
	// same frame (a friend's container take numbered first taking ours back out, a gift lost), and a take judged by the
	// count alone was then given back while the item was in the inventory, in two places. Otherwise both must have
	// happened: the count alone may rise for another reason (an item of that base looted meanwhile), and our copy may
	// leave the world without coming to us (its cell unloaded).
	constexpr TakeState JudgeTake(bool a_copyInWorld, bool a_pickedUp, std::uint32_t a_before, std::uint32_t a_now, std::int32_t a_count)
	{
		if (a_copyInWorld || a_count <= 0) {
			return TakeState::kWaiting;
		}
		return a_pickedUp || std::int64_t{ a_now } - a_before >= a_count ? TakeState::kTaken : TakeState::kWaiting;
	}

	// ---- a press on a friend's stand-in ------------------------------------------------------------------------

	// Where something stands or lies: a reference's position (an actor's is its feet).
	struct Spot
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
	};

	// A dropped item lies at its giver's feet (the engine drops it a step in front of them: 87 to 109 u on the rig), so while the giver stands there
	// the friend's crosshair finds the giver's stand-in, an actor, before our copy at its feet, and a press activates the
	// stand-in. A press on a friend's stand-in takes a copy at its feet instead: one of a_copies (our shown copies, each
	// with the player who dropped it) within STAND_ON_REACH across and STAND_ON_RISE up or down of the stand-in, and no
	// farther from our player than the stand-in is plus STAND_ON_REACH (the press reached the stand-in: a copy on its far
	// side is that much farther, never a floor away beyond it). Never one our player dropped (a_us): pressing a friend is
	// no way to take back our own, which a press on its copy does. The pressed friend's own drop (a_friend) comes first,
	// then anyone else's; of those, the nearest the stand-in. None: nothing. The take still asks the server, as any press
	// on a copy.
	inline constexpr float STAND_ON_REACH = 150.0f;
	inline constexpr float STAND_ON_RISE = 60.0f;

	struct LyingCopy
	{
		Spot          at;
		std::uint32_t owner = 0;  // the player who dropped it
	};

	inline std::optional<std::size_t> UnderStandIn(std::span<const LyingCopy> a_copies, Spot a_standIn, Spot a_player, std::uint32_t a_friend, std::uint32_t a_us)
	{
		const auto distance = [](Spot a_from, Spot a_to) {
			const float dx = a_to.x - a_from.x;
			const float dy = a_to.y - a_from.y;
			const float dz = a_to.z - a_from.z;
			return std::sqrt(dx * dx + dy * dy + dz * dz);
		};
		const float reach = distance(a_player, a_standIn) + STAND_ON_REACH;
		std::optional<std::size_t> best;
		bool                       bestFriends = false;
		float                      bestAcross = 0.0f;
		for (std::size_t i = 0; i < a_copies.size(); ++i) {
			const auto& copy = a_copies[i];
			if (a_us != 0 && copy.owner == a_us) {
				continue;
			}
			const float dx = copy.at.x - a_standIn.x;
			const float dy = copy.at.y - a_standIn.y;
			const float across = dx * dx + dy * dy;
			if (across > STAND_ON_REACH * STAND_ON_REACH || std::abs(copy.at.z - a_standIn.z) > STAND_ON_RISE || distance(a_player, copy.at) > reach) {
				continue;
			}
			const bool friends = a_friend != 0 && copy.owner == a_friend;
			if (!best || (friends && !bestFriends) || (friends == bestFriends && across < bestAcross)) {
				best = i;
				bestFriends = friends;
				bestAcross = across;
			}
		}
		return best;
	}

	// ---- our player's claims ---------------------------------------------------------------------------------

	// Our player pressed Take on a copy: one claim per item until the server answers, and one at a time so a held key
	// doesn't send one a frame. An unanswered claim may go again after CLAIM_RETRY (an answer lost with a reconnect).
	class Claims
	{
	public:
		static constexpr auto CLAIM_RETRY = std::chrono::seconds(5);

		// Whether to claim a_dropId now.
		bool Start(std::uint32_t a_dropId, Clock::time_point a_now)
		{
			if (const auto it = out.find(a_dropId); it != out.end() && a_now - it->second < CLAIM_RETRY) {
				return false;
			}
			if (out.size() >= MAX_OUT) {
				std::erase_if(out, [&](const auto& a_entry) { return a_now - a_entry.second >= CLAIM_RETRY; });
				if (out.size() >= MAX_OUT) {
					return false;
				}
			}
			out[a_dropId] = a_now;
			return true;
		}

		// The server answered (the item went, to us or another).
		bool Answered(std::uint32_t a_dropId) { return out.erase(a_dropId) != 0; }

		[[nodiscard]] bool Waiting(std::uint32_t a_dropId) const { return out.contains(a_dropId); }
		[[nodiscard]] std::size_t Size() const { return out.size(); }
		void Clear() { out.clear(); }

	private:
		static constexpr std::size_t MAX_OUT = 8;
		std::unordered_map<std::uint32_t, Clock::time_point> out;
	};

	// ---- a copy scrapped in workshop mode ----------------------------------------------------------------------

	// Workshop mode scraps a loose item lying in a settlement (its pick test lets loose weapons, armor and junk through):
	// the player gets its components and the game takes the reference away. Our copy of an item lying in the session
	// went that way without a word to anyone: the server still had it lying there, every friend's copy stood on, and
	// ours was placed again as soon as its handle let go, or after the next save, load or walk away. The components and
	// the item both, as often as the player liked. A scrap is our world consuming the item, so it is our player's take.
	enum class CopyGone : std::uint8_t
	{
		kStanding,  // still there as far as we can tell (or hidden, its activation not yet blocked)
		kScrapped,  // scrapped (or stored) in workshop mode: claimed as our take (Scraps)
		kLost,      // its handle names nothing: the game took it (its cell went); placed again
	};

	// Our copy, looked at in a frame: a_resolves (its handle still names a reference), a_named (the workshop's own
	// destroyed event named it: scrapped or stored). Only that event makes it a scrap: a copy merely found gone, in
	// workshop mode or not, may have gone some other way (its cell unloading as the player walks off), and taking it for
	// our take would take the item from its owner for nothing. Gone so, it is lost if its handle went (placed again),
	// else left alone.
	constexpr CopyGone JudgeCopy(bool a_resolves, bool a_named)
	{
		if (a_named) {
			return CopyGone::kScrapped;
		}
		return a_resolves ? CopyGone::kStanding : CopyGone::kLost;
	}

	// Drops our player scrapped (their copy taken away in workshop mode), until the server says who has each. The scrap is
	// claimed as a take (kClaimDrop kTake: no new message): granted, every game removes its copy and the server keeps it as
	// ours, so nobody takes it and no list or saved session lays it down again. Our record says we took it from the moment
	// of the scrap (Record::Took), so a link lost before the answer still settles it as ours with our next record. Lost to
	// a claim that came first (someone took it a moment before), it is theirs, our record says we never had it, and what
	// the scrap put in the workbench is taken back out of it (ScrapYields).
	class Scraps
	{
	public:
		enum class Outcome : std::uint8_t
		{
			kNotScrapped,  // not one of ours: the answer is for something else
			kOurs,         // granted: the item is gone for everyone, its components are ours
			kLost,         // someone else had it first: only our copy went; the item is theirs
		};

		// a_dropId's copy was scrapped here. True the first time: claim it now (a second scrap of it is the same one). Never
		// refused for want of room: a scrap left unclaimed would leave the item lying for the others while our player has
		// its components (the set holds no more than the drops lying about).
		bool Scrapped(std::uint32_t a_dropId)
		{
			if (a_dropId == 0 || out.contains(a_dropId)) {
				return false;
			}
			out.insert(a_dropId);
			return true;
		}

		// The server says who has a_dropId now (0: nobody it remembers, its owner's world has it again).
		Outcome Answered(std::uint32_t a_dropId, std::uint32_t a_takerId, std::uint32_t a_localId)
		{
			if (!out.erase(a_dropId)) {
				return Outcome::kNotScrapped;
			}
			return a_takerId != 0 && a_takerId == a_localId ? Outcome::kOurs : Outcome::kLost;
		}

		// Not placed again while its claim waits (the server still lists it).
		[[nodiscard]] bool Waiting(std::uint32_t a_dropId) const { return out.contains(a_dropId); }
		[[nodiscard]] std::vector<std::uint32_t> Unanswered() const { return { out.begin(), out.end() }; }
		[[nodiscard]] std::size_t Size() const { return out.size(); }
		void Clear() { out.clear(); }

	private:
		std::set<std::uint32_t> out;
	};

	// What each scrap of our copies put in its workbench, so a scrap lost to a friend's claim (Scraps::Outcome::kLost)
	// can be taken back out: the item is theirs, and our player is to keep nothing of it. The workshop's destroyed event
	// names the reference and its workbench; the components (or, stored, the item itself) come into the workbench from
	// nothing (container change events) in the same moment, before or after it. Every destroyed event is noted, our
	// player's own scraps too, and each thing that came in is given to the nearest scrap of that workbench within WINDOW,
	// so our own scraps beside a copy's keep their components. A scrap's yield is known once WINDOW twice over has passed.
	class ScrapYields
	{
	public:
		static constexpr auto        WINDOW = std::chrono::milliseconds(500);
		static constexpr std::size_t MAX_ADDED = 256;   // things come in from nothing, the newest kept
		static constexpr std::size_t MAX_SCRAPS = 64;   // destroyed events waiting for their yield, the newest kept

		struct Item
		{
			std::uint32_t base = 0;
			std::int32_t  count = 0;

			bool operator==(const Item&) const = default;
		};

		struct Yield
		{
			std::uint32_t     dropId = 0;
			std::uint32_t     bench = 0;
			std::vector<Item> items;
		};

		// a_count of a_base came into a_container from nothing.
		void Added(std::uint32_t a_container, std::uint32_t a_base, std::int32_t a_count, Clock::time_point a_at)
		{
			if (a_container == 0 || a_base == 0 || a_count <= 0) {
				return;
			}
			if (added.size() >= MAX_ADDED) {
				added.erase(added.begin());
			}
			added.push_back({ a_container, a_base, a_count, a_at });
		}

		// The workshop took a reference away from a_bench: our copy of a_dropId, or (0) anything else of the settlement's.
		void Destroyed(std::uint32_t a_dropId, std::uint32_t a_bench, Clock::time_point a_at)
		{
			if (a_bench == 0) {
				return;
			}
			if (scraps.size() >= MAX_SCRAPS) {
				scraps.erase(scraps.begin());
			}
			scraps.push_back({ a_dropId, a_bench, a_at });
		}

		// The yields of our copies' scraps now known (other scraps' are let go), each with what it put in its workbench.
		// What a scrap is given is its own: never given again to a scrap after it.
		std::vector<Yield> Due(Clock::time_point a_now)
		{
			std::vector<Yield> due;
			std::vector<bool>  done(scraps.size(), false);
			std::vector<bool>  given(added.size(), false);
			for (std::size_t i = 0; i < scraps.size(); ++i) {
				if (a_now - scraps[i].at < WINDOW * 2) {
					continue;
				}
				done[i] = true;
				Yield yield{ scraps[i].dropId, scraps[i].bench, {} };
				for (std::size_t j = 0; j < added.size(); ++j) {
					if (given[j] || Nearest(added[j]) != i) {
						continue;
					}
					given[j] = true;
					const auto same = std::ranges::find(yield.items, added[j].base, &Item::base);
					if (same != yield.items.end()) {
						same->count += added[j].count;
					} else {
						yield.items.push_back({ added[j].base, added[j].count });
					}
				}
				if (yield.dropId != 0) {
					due.push_back(std::move(yield));
				}
			}
			std::vector<Scrap> waiting;
			for (std::size_t i = 0; i < scraps.size(); ++i) {
				if (!done[i]) {
					waiting.push_back(scraps[i]);
				}
			}
			scraps = std::move(waiting);
			// What was given, and what came in too long ago for any scrap still waiting, is let go.
			std::vector<In> kept;
			for (std::size_t j = 0; j < added.size(); ++j) {
				if (!given[j] && a_now - added[j].at < WINDOW * 4) {
					kept.push_back(added[j]);
				}
			}
			added = std::move(kept);
			return due;
		}

		// What of a lost scrap's yield is taken back out (Drops). A thing with no instance of its own (a_fungible: a
		// component, a misc mod, ammunition, food), where any of that base in the workbench is the same thing, comes out by
		// base: the amount comes out right even if our player moved some out since. An item stored whole (a weapon, an
		// armor, a key) comes out as its own stack (PickStack: the drop's mods and name), never by base, as the engine
		// removes by base whichever it finds first, and our player's own modded or legendary one can sit beside it. Our
		// player's own is never taken; one with no stack that is the item is refused, and the friend has it alone.
		struct TakeBack
		{
			std::vector<Item> out;
			std::vector<Item> whole;
		};

		template <class Fungible>
		static TakeBack PlanTakeBack(const Yield& a_yield, Fungible&& a_fungible)
		{
			TakeBack plan;
			for (const auto& item : a_yield.items) {
				if (item.base == 0 || item.count <= 0) {
					continue;
				}
				(a_fungible(item.base) ? plan.out : plan.whole).push_back(item);
			}
			return plan;
		}

		[[nodiscard]] std::size_t Waiting() const { return scraps.size(); }
		void Clear()
		{
			added.clear();
			scraps.clear();
		}

	private:
		struct In
		{
			std::uint32_t     container = 0;
			std::uint32_t     base = 0;
			std::int32_t      count = 0;
			Clock::time_point at{};
		};
		struct Scrap
		{
			std::uint32_t     dropId = 0;
			std::uint32_t     bench = 0;
			Clock::time_point at{};
		};

		// The scrap of the same workbench nearest in time to what came in, within WINDOW (SIZE_MAX: none).
		[[nodiscard]] std::size_t Nearest(const In& a_in) const
		{
			std::size_t best = SIZE_MAX;
			auto        bestGap = WINDOW + Clock::duration{ 1 };
			for (std::size_t i = 0; i < scraps.size(); ++i) {
				if (scraps[i].bench != a_in.container) {
					continue;
				}
				const auto gap = a_in.at > scraps[i].at ? a_in.at - scraps[i].at : scraps[i].at - a_in.at;
				if (gap <= WINDOW && gap < bestGap) {
					best = i;
					bestGap = gap;
				}
			}
			return best;
		}

		std::vector<In>    added;
		std::vector<Scrap> scraps;
	};

	// ---- grants waiting for the take at hand ---------------------------------------------------------------

	// One take is finished at a time (Drops' `taking`): it is judged done by our player's count of its base, read against the
	// count when it began, and a second take started in the same frame would leave the first unjudged, so never recorded (a
	// dupe at the next welcome, when the server lays out again what our record lacks) or never tried again (a loss). Two
	// grants reach our game in one frame when our player pressed Take on two copies in quick succession and the server
	// answered both at once (a hitch of the server, or the network bunching them). A grant that comes while another take is
	// being finished waits here, in the order the grants came, and its take starts once that one is done (recorded or given
	// back). Each keeps the drop as it lay, which its take needs. Full (MAX), a grant is not kept: the caller gives it back.
	class GrantsWaiting
	{
	public:
		static constexpr std::size_t MAX = 16;

		// Keeps a grant of a_dropId; false (nothing kept) when it waits already, or the queue is full.
		bool Add(std::uint32_t a_dropId, std::optional<Protocol::DroppedItem> a_drop)
		{
			if (a_dropId == 0 || Has(a_dropId) || waiting.size() >= MAX) {
				return false;
			}
			waiting.push_back({ a_dropId, std::move(a_drop) });
			return true;
		}

		[[nodiscard]] bool Has(std::uint32_t a_dropId) const
		{
			return std::ranges::any_of(waiting, [&](const Grant& a_grant) { return a_grant.dropId == a_dropId; });
		}

		// The oldest grant waiting, taken off the queue.
		struct Grant
		{
			std::uint32_t                         dropId = 0;
			std::optional<Protocol::DroppedItem> drop;
		};
		std::optional<Grant> Next()
		{
			if (waiting.empty()) {
				return std::nullopt;
			}
			auto grant = std::move(waiting.front());
			waiting.erase(waiting.begin());
			return grant;
		}

		// Every grant waiting, taken off the queue (a save, a load or a link lost settles them).
		std::vector<Grant> TakeAll() { return std::exchange(waiting, {}); }

		[[nodiscard]] std::size_t Size() const { return waiting.size(); }
		[[nodiscard]] bool        Empty() const { return waiting.empty(); }
		void                      Clear() { waiting.clear(); }

	private:
		std::vector<Grant> waiting;  // oldest first
	};

	// ---- our drops the server hasn't confirmed ---------------------------------------------------------------

	// Our drops our game swapped for a copy (kPlaced sent) that the server hasn't yet said lie there. The server forgets
	// an offer whose dropper leaves before their kPlaced reaches it, so if we leave first the item would be in no world:
	// our game gives each one left here back to our world instead (and our record no longer says it left). The server
	// tells us once it lies there (kDropPlaced, as everyone), or by its list or someone's take of it.
	class Unconfirmed
	{
	public:
		static constexpr std::size_t MAX = 64;

		void Swapped(const Protocol::DroppedItem& a_drop)
		{
			if (a_drop.dropId != 0 && (out.size() < MAX || out.contains(a_drop.dropId))) {
				out[a_drop.dropId] = a_drop;
			}
		}

		// The server says it lies there (or lay there: someone took it).
		void Heard(std::uint32_t a_dropId) { out.erase(a_dropId); }

		// We left: the ones never heard of, in the order they were dropped, to be given back to our world.
		std::vector<Protocol::DroppedItem> TakeAll()
		{
			std::vector<Protocol::DroppedItem> all;
			for (auto& [id, drop] : out) {
				all.push_back(std::move(drop));
			}
			out.clear();
			return all;
		}

		[[nodiscard]] bool Waiting(std::uint32_t a_dropId) const { return out.contains(a_dropId); }
		[[nodiscard]] std::size_t Size() const { return out.size(); }
		void Clear() { out.clear(); }

	private:
		std::map<std::uint32_t, Protocol::DroppedItem> out;
	};

	// ---- what our world holds of the session's transfers ------------------------------------------------------

	// Per session (a save may have played in more than one: a host's and a friend's), what the transfers did to our world:
	// the drops whose item left it (by our game's nonce) and the drops it took in (by drop ID). Saved in the co-save with
	// each save, read back with it, and sent to the server after every welcome and load (Protocol::DropRecord).
	class Record
	{
	public:
		static constexpr std::size_t MAX_SESSIONS = 8;
		static constexpr std::uint16_t VERSION = 1;

		// We are in a_session now (its welcome): its entry is the one changed and sent.
		void Bind(std::uint64_t a_session)
		{
			current = a_session;
			if (a_session == 0) {
				return;
			}
			auto it = std::ranges::find(sessions, a_session, &Session::id);
			if (it == sessions.end()) {
				if (sessions.size() >= MAX_SESSIONS) {
					sessions.erase(sessions.begin());  // the one played longest ago
				}
				sessions.push_back({ a_session, {}, {} });
			} else {
				std::rotate(it, it + 1, sessions.end());  // the most recent last
			}
		}

		[[nodiscard]] std::uint64_t Current() const { return current; }

		// An item we dropped left our world (our copy of it is the session's now).
		void Made(std::uint64_t a_nonce)
		{
			if (auto* session = Find(current); session && !std::ranges::contains(session->made, a_nonce)) {
				Trim(session->made);
				session->made.push_back(a_nonce);
			}
		}

		// An item we dropped is back in our world after all (the server may never have heard we swapped it out: Unconfirmed).
		void Unmade(std::uint64_t a_nonce)
		{
			if (auto* session = Find(current)) {
				std::erase(session->made, a_nonce);
			}
		}

		// An item lying in the session is in our player's inventory now.
		void Took(std::uint32_t a_dropId)
		{
			if (auto* session = Find(current); session && !std::ranges::contains(session->taken, a_dropId)) {
				Trim(session->taken);
				session->taken.push_back(a_dropId);
			}
		}

		// An item we recorded as taken is not in our world after all: our copy was scrapped, but someone else was granted it
		// (DropBook::Scraps).
		void Untook(std::uint32_t a_dropId)
		{
			if (auto* session = Find(current)) {
				std::erase(session->taken, a_dropId);
			}
		}

		[[nodiscard]] bool HasMade(std::uint64_t a_nonce) const
		{
			const auto* session = Find(current);
			return session && std::ranges::contains(session->made, a_nonce);
		}

		[[nodiscard]] bool HasTaken(std::uint32_t a_dropId) const
		{
			const auto* session = Find(current);
			return session && std::ranges::contains(session->taken, a_dropId);
		}

		// What to tell the server of the session we are in.
		[[nodiscard]] Protocol::DropRecord ForServer() const
		{
			Protocol::DropRecord out;
			out.sessionId = current;
			if (const auto* session = Find(current)) {
				out.made = session->made;
				out.taken = session->taken;
			}
			return out;
		}

		[[nodiscard]] bool Empty() const { return sessions.empty(); }

		// The co-save's bytes: the version, then each session's entry.
		[[nodiscard]] std::vector<std::uint8_t> Save() const
		{
			std::vector<std::uint8_t> out;
			const auto                put = [&](const auto& a_value) {
				const auto* bytes = reinterpret_cast<const std::uint8_t*>(&a_value);
				out.insert(out.end(), bytes, bytes + sizeof(a_value));
			};
			put(VERSION);
			put(static_cast<std::uint8_t>(sessions.size()));
			for (const auto& session : sessions) {
				put(session.id);
				put(static_cast<std::uint16_t>(session.made.size()));
				for (const auto nonce : session.made) {
					put(nonce);
				}
				put(static_cast<std::uint16_t>(session.taken.size()));
				for (const auto id : session.taken) {
					put(id);
				}
			}
			return out;
		}

		// A save's record (nothing if it can't be read: a damaged record holds no transfers). The session we are in stays.
		static std::optional<Record> Load(std::span<const std::uint8_t> a_bytes)
		{
			std::size_t offset = 0;
			const auto  take = [&](auto& a_value) {
				if (offset + sizeof(a_value) > a_bytes.size()) {
					return false;
				}
				std::memcpy(&a_value, a_bytes.data() + offset, sizeof(a_value));
				offset += sizeof(a_value);
				return true;
			};
			std::uint16_t version = 0;
			std::uint8_t  count = 0;
			if (!take(version) || version != VERSION || !take(count) || count > MAX_SESSIONS) {
				return std::nullopt;
			}
			Record record;
			for (std::uint8_t i = 0; i < count; ++i) {
				Session       session;
				std::uint16_t made = 0;
				if (!take(session.id) || !take(made) || made > Protocol::MAX_DROP_RECORD) {
					return std::nullopt;
				}
				session.made.resize(made);
				for (auto& nonce : session.made) {
					if (!take(nonce)) {
						return std::nullopt;
					}
				}
				std::uint16_t taken = 0;
				if (!take(taken) || taken > Protocol::MAX_DROP_RECORD) {
					return std::nullopt;
				}
				session.taken.resize(taken);
				for (auto& id : session.taken) {
					if (!take(id)) {
						return std::nullopt;
					}
				}
				record.sessions.push_back(std::move(session));
			}
			if (offset != a_bytes.size()) {
				return std::nullopt;
			}
			return record;
		}

		// A loaded save's record replaces ours (the world it describes is the save's; a revert's is empty); we are still in
		// the session we were, bound again (Bind): a save from before it has no entry for it, and our transfers from now on
		// go into a fresh one rather than nowhere.
		void Replace(Record a_loaded)
		{
			const auto session = current;
			*this = std::move(a_loaded);
			current = 0;
			Bind(session);
		}

	private:
		struct Session
		{
			std::uint64_t              id = 0;
			std::vector<std::uint64_t> made;
			std::vector<std::uint32_t> taken;
		};

		Session* Find(std::uint64_t a_session)
		{
			const auto it = std::ranges::find(sessions, a_session, &Session::id);
			return a_session != 0 && it != sessions.end() ? &*it : nullptr;
		}

		const Session* Find(std::uint64_t a_session) const
		{
			const auto it = std::ranges::find(sessions, a_session, &Session::id);
			return a_session != 0 && it != sessions.end() ? &*it : nullptr;
		}

		// The oldest goes past the wire's cap: the server forgets its oldest takes too (DropStore::Limits::taken).
		template <class T>
		static void Trim(std::vector<T>& a_list)
		{
			if (a_list.size() >= Protocol::MAX_DROP_RECORD) {
				a_list.erase(a_list.begin());
			}
		}

		std::vector<Session> sessions;
		std::uint64_t        current = 0;
	};

	// One stack of a container's items of one base, as Drops reads it from the engine's inventory list.
	struct StackInfo
	{
		std::uint32_t              count = 0;
		bool                       instanced = false;  // it has instance data of its own (a weapon's or an armor's mods)
		std::vector<std::uint32_t> mods;               // its mods, sorted
		std::string                name;               // the name the player gave it; empty: the game's own
	};

	// Which stack of a container's items of the drop's base is the drop itself (its mods and name, as the friend's game
	// reported it; a drop with no name of its own takes any name, as Drops::TakeBack does): that one comes out, never
	// another of the same base, which may be our player's own. With none that is the item: any of them if none has an instance of its own (they are all the same thing, a key or a plain item);
	// else nothing (refused).
	struct StackPick
	{
		enum class Kind
		{
			kNone,   // no stack is the item: nothing is taken
			kAny,    // all of the base are the same thing: by base
			kStack,  // stack number index
		};
		Kind          kind = Kind::kNone;
		std::uint32_t index = 0;

		bool operator==(const StackPick&) const = default;
	};

	inline StackPick PickStack(const std::vector<StackInfo>& a_stacks, const Protocol::DroppedItem& a_drop, std::int32_t a_count)
	{
		if (a_count <= 0) {
			return {};
		}
		std::vector<std::uint32_t> wanted;
		for (const auto& mod : a_drop.mods) {
			wanted.push_back(mod.mod);
		}
		std::ranges::sort(wanted);
		bool          instanced = false;
		std::uint64_t total = 0;
		for (std::uint32_t i = 0; i < a_stacks.size(); ++i) {
			const auto& stack = a_stacks[i];
			instanced = instanced || stack.instanced;
			total += stack.count;
			if (stack.count < static_cast<std::uint32_t>(a_count)) {
				continue;
			}
			// A drop with mods is the stack with exactly those; one with none (a plain item) is any stack with none.
			const bool modsMatch = a_drop.mods.empty() ? !stack.instanced || stack.mods.empty() : stack.mods == wanted;
			const bool nameMatch = a_drop.name.empty() || Protocol::Utf8Prefix(stack.name, Protocol::MAX_ITEM_NAME_LENGTH) == a_drop.name;
			if (modsMatch && nameMatch) {
				return { StackPick::Kind::kStack, i };
			}
		}
		if (!instanced && total >= static_cast<std::uint64_t>(a_count)) {
			return { StackPick::Kind::kAny, 0 };
		}
		return {};
	}
}
