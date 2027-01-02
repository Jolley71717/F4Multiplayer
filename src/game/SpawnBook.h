#pragma once

#include "game/FrameShare.h"
#include "game/HandOffClaim.h"
#include "game/RemoteEdits.h"
#include "game/SpawnPlaces.h"
#include "game/StandInHold.h"

#include "Protocol.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// NPCs a game makes at runtime (a random encounter's raiders, an ambush, a settlement's attackers) have ids (0xFF......)
// that are that game's own: the same id names something else, or nothing, in every other game. So each one our game
// makes is shared under a spawn id (Protocol::IsSpawnRef) the server grants us: our game runs it for good, and every
// other game places a copy of it, which NpcSync mirrors like any NPC another game runs, by that id. Hits, deaths, health
// and shots name the spawn id on the wire; each game looks up its own NPC under it here.
//
// Power armor frames a game made at runtime are shared the same way (FrameShare::SharesMade): a spawn whose base is a
// frame, run by the game that made it, a copy of which every other game places where it stands (Theirs::DecideFrame).
//
// Two books: Ours (our NPCs and frames and their spawn ids) and Theirs (friends' spawns and the copies we place of
// them), with when a copy is placed and when it goes. Kept free of the game so it can be tested (tests/SpawnTests.cpp
// plays two games' books against a real server).
namespace SpawnBook
{
	using Clock = std::chrono::steady_clock;
	using RemoteEdits::Spot;

	// The spawn id asked for first is the NPC's own id (friends' logs then name it as ours do); while one is taken (a
	// friend's game shares one under it), others spread over the runtime range. Never 0xFF000000.
	constexpr std::uint32_t CandidateId(std::uint32_t a_local, std::uint32_t a_attempt)
	{
		if (a_attempt == 0 && Protocol::IsSpawnRef(a_local)) {
			return a_local;
		}
		std::uint32_t h = a_local * 0x9E3779B1u + a_attempt * 0x85EBCA77u;
		h ^= h >> 15;
		h *= 0x2C1B3C6Du;
		h ^= h >> 12;
		const std::uint32_t id = 0xFF000000u | (h & 0x00FFFFFFu);
		return Protocol::IsSpawnRef(id) ? id : 0xFF000001u;
	}

	// What a runtime NPC was placed from, as every game has it. A leveled NPC's own base is a copy the game made
	// (0xFF......); its leveled data names the NPCs it was put together from (a_templates, the traits' first) and the one it
	// was placed as (a_original: a leveled one, whose list each game rolls on its own). The first template that is a whole
	// NPC (no template of its own) comes out the same wherever it is placed, so it is what copies are placed from; then
	// the original; then the NPC's own base, when that is a plugin's. 0 when there is none: the NPC isn't shared.
	struct Base
	{
		std::uint32_t id = 0;
		bool          npc = false;           // an NPC (not a leveled list or anything else)
		bool          usesTemplate = false;  // its traits come from another (a leveled list's roll)
	};

	inline std::uint32_t PickBase(const Base& a_own, std::span<const Base> a_templates, const Base& a_original)
	{
		for (const auto& base : a_templates) {
			if (base.npc && !base.usesTemplate && Protocol::IsShareableRef(base.id)) {
				return base.id;
			}
		}
		if (a_original.npc && Protocol::IsShareableRef(a_original.id)) {
			return a_original.id;
		}
		return a_own.npc && Protocol::IsShareableRef(a_own.id) ? a_own.id : 0;
	}

	// ---- A friend's NPC our game has no reference of ----------------------------------------------------------------
	//
	// A plugin's NPC is the same reference in every game, so NpcSync mirrors a friend's onto ours. But a reference its
	// plugin stores as temporary is in a game only while its cell is loaded there, and a quest can take one far from its
	// cell: the random encounter RETravelKMK04 moves its Mr Gutsy (REMisterGutsy01REF, 0002F61D, a temporary reference in
	// the interior REHoldingCell) onto the road where its player is. Their game runs it and sends its states; in a friend's
	// beside them the holding cell is not loaded, our game has no such reference, and every state of it came to nothing:
	// no Mr Gutsy and no fight (a Nexus report on 0.9.2). Such an NPC is placed here as a friend's spawn is (Theirs, under
	// the reference's own id: Protocol::IsShareableRef, never a spawn id), from the NPC its owner's roll of it was put
	// together from (the session's roll, NpcSync::RollOf; PickBase over its templates, then the NPC it was placed as).
	// 0 when there is none: an NPC that is not leveled has no roll, and nothing here names what it is.
	template <class BaseOf>
	std::uint32_t AbsentBase(const Protocol::NpcIdentity* a_roll, BaseOf&& a_baseOf)
	{
		if (!a_roll || a_roll->mask == 0) {
			return 0;
		}
		std::array<Base, Protocol::IDENTITY_TEMPLATES> templates{};
		std::size_t                                    count = 0;
		for (std::size_t i = 0; i < templates.size(); ++i) {
			if ((a_roll->mask >> i) & 1u && a_roll->templates[i] != 0) {
				templates[count++] = a_baseOf(a_roll->templates[i]);
			}
		}
		return PickBase({}, std::span{ templates.data(), count }, a_roll->originalBase != 0 ? a_baseOf(a_roll->originalBase) : Base{});
	}

	// What one of a friend's states of a plugin's NPC asks of our book (Spawns::Absent).
	enum class AbsentStep : std::uint8_t
	{
		kOurs,    // our game has the reference: NpcSync mirrors (or brings in) ours, the book holds no copy of it
		// Past KEEP_RANGE of our player (or in another place): not booked, so far NPCs never fill the book a friend's spawn
		// needs room in, and a booking with no copy placed is let go (booked afresh once its states come in range).
		kFar,
		kKnown,   // the book holds it already, for this owner and not over: the state moves our copy
		kNoBase,  // nothing names what to place it from (no roll of it has come, or none of its NPCs is one we place)
		kAdd,     // booked now, from its base: placed as a friend's spawn is (Theirs::Decide), and mirrored under its id
	};

	// a_here: our game has a reference under the id. a_near: where its owner's game has it is within KEEP_RANGE of our
	// player. a_knownOwner: who the book holds it for, 0 if it holds none (or the one it holds is over: died or let go
	// of). A change of hands books it afresh for the new owner. a_base is looked up only for one to book (Spawns::Absent:
	// AbsentBase reads the roll and its forms), 0 otherwise.
	constexpr AbsentStep DecideAbsent(bool a_here, bool a_near, std::uint32_t a_knownOwner, std::uint32_t a_owner, std::uint32_t a_base)
	{
		if (a_here) {
			return AbsentStep::kOurs;
		}
		if (!a_near) {
			return AbsentStep::kFar;
		}
		if (a_knownOwner != 0 && a_knownOwner == a_owner) {
			return AbsentStep::kKnown;
		}
		return a_base == 0 ? AbsentStep::kNoBase : AbsentStep::kAdd;
	}

	// Why a runtime NPC of ours, once it is hostile to our player or fighting, is not reported yet: the log says it once
	// per NPC, so that "the friend never saw it" can be told from "our game never shared it". Nothing is none.
	enum class Block : std::uint8_t
	{
		kNone,
		kNoBase,   // no NPC every game can place it from (PickBase): all its templates have templates of their own, and its own base is the game's copy
		kNoPlace,  // not in one cell or one worldspace (the report has to name one)
	};

	constexpr Block ShareBlock(std::uint32_t a_base, bool a_placeKnown)
	{
		return a_base == 0 ? Block::kNoBase : (!a_placeKnown ? Block::kNoPlace : Block::kNone);
	}

	constexpr std::string_view BlockName(Block a_block)
	{
		switch (a_block) {
		case Block::kNoBase:
			return "no base the friend's game can place it from";
		case Block::kNoPlace:
			return "not in a cell or a worldspace, or at no finite spot";
		default:
			return "none";
		}
	}

	// ---- Ours: NPCs our game made, shared under spawn ids --------------------------------------------------------

	class Ours
	{
	public:
		static constexpr auto        ANSWER_WAIT = std::chrono::seconds(5);    // a report never answered (dropped in a flood) is made again
		static constexpr auto        REFUSED_WAIT = std::chrono::seconds(10);  // a refused NPC is offered again after this

		// One of our runtime NPCs that is ours to share (Spawns decides which): the spawn id to report it under now, if any.
		// Not while one is reported and unanswered (for ANSWER_WAIT), nor for REFUSED_WAIT after a refusal, nor past
		// its group's places (SpawnPlaces.h).
		// a_taken(id): a friend's game shares a spawn under that id (Theirs::Knows).
		// a_handle: its reference's. Another NPC under an ID we shared one by before (UsedIds.h) is a new spawn: it waits out no
		// refusal of the old one's, and asks for another id, so nothing said of the old spawn meanwhile is taken as its.
		template <class Taken>
		std::optional<std::uint32_t> Offer(std::uint32_t a_local, std::uint32_t a_handle, Clock::time_point a_now, Taken&& a_taken, SpawnPlaces::Group a_group = SpawnPlaces::Group::kFight)
		{
			LetGoOfOther(a_local, a_handle);
			if (Unsendable(a_local, a_handle)) {
				return std::nullopt;
			}
			if (const auto known = byLocal.find(a_local); known != byLocal.end()) {
				auto& entry = byId.at(known->second);
				if (entry.confirmed || a_now - entry.reportedAt < ANSWER_WAIT) {
					return std::nullopt;
				}
				entry.reportedAt = a_now;  // unanswered: asked again, under the same id
				return known->second;
			}
			std::uint32_t attempt = 0;
			if (const auto it = refused.find(a_local); it != refused.end()) {
				const bool other = it->second.handle != a_handle;
				if (!other && a_now - it->second.at < REFUSED_WAIT) {
					return std::nullopt;
				}
				attempt = it->second.attempt + (other ? 1u : 0u);
				refused.erase(it);
			}
			if (!HasRoom(a_group)) {
				return std::nullopt;
			}
			std::uint32_t id = 0;
			for (std::uint32_t tries = 0; tries < 16; ++tries, ++attempt) {
				const auto candidate = CandidateId(a_local, attempt);
				if (!byId.contains(candidate) && !a_taken(candidate)) {
					id = candidate;
					break;
				}
			}
			if (id == 0) {
				return std::nullopt;
			}
			byId[id] = { a_local, a_handle, false, a_now, attempt, a_group };
			byLocal[a_local] = id;
			return id;
		}

		// The reference with a_local's ID is a_handle's now: a spawn of another that had the ID before is let go of (its id is
		// in no scan of ours any more, so NpcSync releases it). True when there was one.
		bool LetGoOfOther(std::uint32_t a_local, std::uint32_t a_handle)
		{
			const auto known = byLocal.find(a_local);
			if (known == byLocal.end()) {
				return false;
			}
			const auto it = byId.find(known->second);
			if (it->second.handle == a_handle) {
				return false;
			}
			if (refused.size() < MAX_REFUSED || refused.contains(a_local)) {
				refused[a_local] = { it->second.reportedAt, it->second.attempt, it->second.handle };
			}
			byId.erase(it);
			byLocal.erase(known);
			return true;
		}

		// Whether a new one of that group has a place: each group's are counted apart.
		[[nodiscard]] bool HasRoom(SpawnPlaces::Group a_group) const { return Count(a_group) < SpawnPlaces::LimitOf(a_group).game; }

		// How many of ours of that group are reported (answered or not).
		[[nodiscard]] std::size_t Count(SpawnPlaces::Group a_group) const
		{
			return static_cast<std::size_t>(std::ranges::count_if(byId, [&](const auto& a_entry) { return a_entry.second.group == a_group; }));
		}

		// The server named who runs a spawn id (in answer to our report, or to everyone): ours confirms it. Anyone
		// else's, or nobody's, ends ours there: refused (another game shares under that id, which we then don't ask for
		// again; or no room), or let go of (released, dead). What was refused or let go of waits REFUSED_WAIT.
		// Whether the id was one of ours.
		bool Answered(std::uint32_t a_id, std::uint32_t a_owner, std::uint32_t a_localPlayer, Clock::time_point a_now)
		{
			const auto it = byId.find(a_id);
			if (it == byId.end()) {
				return false;
			}
			if (a_owner != 0 && a_owner == a_localPlayer) {
				it->second.confirmed = true;
				return true;
			}
			if (refused.size() >= MAX_REFUSED) {
				std::erase_if(refused, [&](const auto& a_entry) { return a_now - a_entry.second.at >= REFUSED_WAIT; });
			}
			if (refused.size() < MAX_REFUSED) {
				refused[it->second.local] = { a_now, it->second.attempt + (a_owner != 0 ? 1u : 0u), it->second.handle };
			}
			byLocal.erase(it->second.local);
			byId.erase(it);
			return true;
		}

		// Our report of it could not be sent: the session has no name for what it names. Its place is free again, and it is not
		// offered again: while the session's plugins are the same when it is its base that has none (a_base: an NPC of a mod the
		// host's game lacks), or for REFUSED_WAIT when it is where it stands. Up to 0.49.2 it kept its place, asked again every
		// ANSWER_WAIT, and a mod's NPCs could take all the places from those the friends could see. Whether the id was one of ours.
		bool Unsent(std::uint32_t a_id, bool a_base, Clock::time_point a_now)
		{
			const auto it = byId.find(a_id);
			if (it == byId.end() || it->second.confirmed) {
				return false;
			}
			const auto local = it->second.local;
			const auto handle = it->second.handle;
			Answered(a_id, 0, 0, a_now);
			if (a_base) {
				if (unsendable.size() >= MAX_REFUSED) {
					unsendable.clear();
				}
				unsendable[local] = handle;
			}
			return true;
		}

		// One of ours the session has no name for (Unsent): there is no use in offering it. Another reference with its ID is not it.
		bool Unsendable(std::uint32_t a_local, std::uint32_t a_handle)
		{
			const auto it = unsendable.find(a_local);
			if (it == unsendable.end()) {
				return false;
			}
			if (it->second != a_handle) {
				unsendable.erase(it);
				return false;
			}
			return true;
		}
		[[nodiscard]] bool Unsendable(std::uint32_t a_local) const { return unsendable.contains(a_local); }

		// The session's plugins changed (a joiner brought some): what had no name may have one now.
		void PluginsChanged() { unsendable.clear(); }

		// The spawn id the server granted for our NPC, 0 if none (not shared, or not granted yet).
		[[nodiscard]] std::uint32_t IdOf(std::uint32_t a_local) const
		{
			const auto it = byLocal.find(a_local);
			return it != byLocal.end() && byId.at(it->second).confirmed ? it->second : 0;
		}

		// The spawn id our NPC is reported under and the server has not answered yet, 0 if none.
		[[nodiscard]] std::uint32_t UnansweredIdOf(std::uint32_t a_local) const
		{
			const auto it = byLocal.find(a_local);
			return it != byLocal.end() && !byId.at(it->second).confirmed ? it->second : 0;
		}

		// Our NPC reported under a spawn id the server has not answered yet, 0 if none.
		[[nodiscard]] std::uint32_t LocalUnanswered(std::uint32_t a_id) const
		{
			const auto it = byId.find(a_id);
			return it != byId.end() && !it->second.confirmed ? it->second.local : 0;
		}

		// Our NPC under a spawn id granted to us, 0 if none.
		[[nodiscard]] std::uint32_t LocalOf(std::uint32_t a_id) const
		{
			const auto it = byId.find(a_id);
			return it != byId.end() && it->second.confirmed ? it->second.local : 0;
		}

		// Reported (answered or not) under this id.
		[[nodiscard]] bool Holds(std::uint32_t a_id) const { return byId.contains(a_id); }

		// Our NPC or frame is reported (answered or not).
		[[nodiscard]] bool Shares(std::uint32_t a_local) const { return byLocal.contains(a_local); }

		[[nodiscard]] std::size_t Size() const { return byId.size(); }

		// Every spawn id reported (answered or not).
		[[nodiscard]] std::vector<std::uint32_t> Ids() const
		{
			std::vector<std::uint32_t> ids;
			ids.reserve(byId.size());
			for (const auto& [id, entry] : byId) {
				ids.push_back(id);
			}
			return ids;
		}

		void Clear()
		{
			byId.clear();
			byLocal.clear();
			refused.clear();
			unsendable.clear();
		}

	private:
		static constexpr std::size_t MAX_REFUSED = 1024;

		struct Entry
		{
			std::uint32_t     local = 0;
			std::uint32_t     handle = 0;  // its reference's: another may have its ID later
			bool              confirmed = false;
			Clock::time_point reportedAt{};
			std::uint32_t     attempt = 0;  // which CandidateId it is
			SpawnPlaces::Group group = SpawnPlaces::Group::kFight;  // whose places it takes one of
		};
		struct Refusal
		{
			Clock::time_point at{};
			std::uint32_t     attempt = 0;  // the CandidateId to ask for next
			std::uint32_t     handle = 0;   // whose it was
		};
		std::unordered_map<std::uint32_t, Entry>         byId;
		std::unordered_map<std::uint32_t, std::uint32_t> byLocal;
		std::unordered_map<std::uint32_t, Refusal>       refused;  // by our NPC
		std::unordered_map<std::uint32_t, std::uint32_t> unsendable;  // by our NPC, its reference's handle (Unsent)
	};

	// ---- Theirs: friends' spawns, and our copies of them -----------------------------------------------------------

	// A copy is placed while our player stands within PLACE_RANGE of where its owner's game has it, in the same space,
	// and the owner's stand-in within OWNER_RANGE of it: their game's word for an NPC near them, not across the map. It
	// goes when our player is farther than KEEP_RANGE from it (placed again on coming back) and when its owner's game lets
	// it go (unloaded, or the owner left) while alive. A dead one's corpse is not ours to delete: where a living copy
	// would go, it is handed to our game as it lies (Theirs::LeavesCorpse).
	constexpr float PLACE_RANGE = 6000.0f;
	constexpr float OWNER_RANGE = 8000.0f;
	constexpr float KEEP_RANGE = 9000.0f;
	constexpr int   PLACE_TRIES = 3;  // placing it failed this often: left unplaced
	constexpr auto  PLACE_RETRY = std::chrono::seconds(5);
	// A copy just placed has no 3D for a moment (the engine loads it on another thread): it counts as unloaded only once
	// its 3D is still missing this long after it was placed, or has gone.
	constexpr auto  LOAD_WAIT = std::chrono::seconds(10);
	// A friend's NPC our game has no reference of (Spawns::Absent), with our copy placed, that nobody runs (an owner of
	// 0): its owner's game may have handed it off to ours, which cannot claim what it has no reference of, and claims it
	// back after HandOffClaim::CLAIM_WAIT. Our copy is kept that long and the time the claim takes to come round (their
	// game's next scan, the server, the way here), not deleted and placed again: Theirs::Unrun.
	constexpr auto  UNRUN_GRACE = HandOffClaim::CLAIM_WAIT + std::chrono::seconds(2);

	// A friend's frame given back from a loan (kFrameReturned) stands where its borrower got out of it, in every game, from
	// that moment: our copy is placed there (Theirs::GivenBack), not where the owner's frame stood as it was lent, which
	// is all our book had of it (a lent frame never moves in its owner's game). The owner's states sent before their game
	// heard of the return still say the old spot, and come in after it: for this long, one farther than
	// FrameShare::NUDGE_LIMIT from where it was given back is not taken (Theirs::Moved), so our copy is not sent back to
	// the old spot and placed again a moment later. Past it, the owner's word stands, wherever their game has the frame.
	constexpr auto RETURN_HOLD = std::chrono::seconds(5);

	inline bool HoldsReturn(const std::optional<Spot>& a_givenBack, Clock::duration a_since, const Spot& a_state)
	{
		return a_givenBack && a_since >= Clock::duration::zero() && a_since < RETURN_HOLD && !RemoteEdits::Within(RemoteEdits::Distance(*a_givenBack, a_state), FrameShare::NUDGE_LIMIT);
	}

	// A runtime NPC of our own standing this close to where a friend's game has a spawn of theirs stands for it
	// (Facts::oursThere). Two players crossing one random encounter's trigger each roll the encounter in their own game,
	// at the same markers, and each game shared its NPCs: every raider stood twice in each game, our own and the copy of
	// the friend's, on top of each other (a Nexus report on 0.10.0). A group spawns at its markers together, so one of
	// ours within this of a copy's spot is the same encounter's, whichever of the group's NPCs it is.
	constexpr float NPC_SAME_SPOT = 128.0f;

	// Whether a runtime NPC of our own there is the same encounter's NPC as a friend's spawn, so it stands for it: placed
	// from the same NPC (PickBase's choice, a_ourBase against the spawn's base), or rolled from the same leveled NPC (its
	// original, against the friend's roll of the spawn; 0 where either isn't known). Hostility alone is no match: in a
	// mixed fight a raider of ours beside a friend's spawn of another encounter (their gunner) is not it, and the friend's
	// spawn, still fighting them, must not vanish from our game.
	[[nodiscard]] constexpr bool StandsFor(std::uint32_t a_ourBase, std::uint32_t a_ourOriginal, std::uint32_t a_spawnBase, std::uint32_t a_spawnOriginal)
	{
		return (a_ourBase != 0 && a_ourBase == a_spawnBase) || (a_ourOriginal != 0 && a_ourOriginal == a_spawnOriginal);
	}

	// A friend's vehicle (an actor the engine seats riders on: a vertibird) is shared as any NPC once it fights, and each
	// game placed a copy of the other's quest bird beside its own (GitHub #692): two birds of one quest, and at the
	// Prydwen the copy parked on the pad on top of ours, 15 units off, where E to get off found no way out (GitHub #693).
	// OursThere could not catch it: the two birds fly the same path a little apart in time (265 to 2052 units on the
	// rig), never within NPC_SAME_SPOT, and it only ever withholds a copy about to be placed, never one placed already.
	//
	// So a vehicle's copy has two rules of its own, for one placed or about to be:
	// - The vehicle our player rides, one our own game made that stands for the friend's (StandsFor: the same quest's bird,
	//   or the same encounter's), within VEHICLE_SAME_RIDE of where their game has theirs, is its answer: no copy beside it,
	//   and a placed one goes. The friend is still seen: their stand-in sits in ours (Rides).
	// - A vehicle's copy never stands within VEHICLE_CLEARANCE of another vehicle here (one of our own game's, or another
	//   friend's copy placed before it): not placed there, and a placed one that comes there goes. Two birds that close
	//   overlap, and a rider of either may have no room to get off.
	// A copy our player or a friend's stand-in rides is never taken from under them. A vehicle that is dead (a bird shot
	// down) counts for neither rule: a wreck is no ride, and keeps no living friend's bird away. Each rule withholds a copy from a little farther than it
	// discards one (VEHICLE_MARGIN), so a copy at the edge is not placed and deleted over and over.
	constexpr float VEHICLE_SAME_RIDE = 4096.0f;
	// Two vertibirds' half-diagonals (their bounds are +-558 by +-603 units: 822 each) and a rider's room to get off.
	constexpr float VEHICLE_CLEARANCE = 2.0f * 822.0f + 128.0f;
	constexpr float VEHICLE_MARGIN = 256.0f;

	// What the game sees around a friend's vehicle, for VehicleWhy.
	struct VehicleFacts
	{
		bool                 vehicle = false;  // the spawn is a vehicle (its race is a vertibird's, or it has passenger mounts)
		bool                 ridden = false;   // our player, or a friend's stand-in, rides our copy of it
		std::optional<float> ourRide;          // how far from where their game has it the vehicle our player rides is, when that one is our own game's and stands for it
		std::optional<float> nearest;          // how far from it the nearest other vehicle here is (ours, or a copy placed before it)
	};

	enum class VehicleKeep : std::uint8_t
	{
		kFree,      // nothing of these rules keeps it
		kOurRide,   // the vehicle our player rides is its answer
		kInTheWay,  // it would stand on or beside another vehicle
	};

	// Whether a friend's vehicle has no copy here (a_placed: one placed already goes; else none is placed).
	constexpr VehicleKeep VehicleWhy(const VehicleFacts& a_facts, bool a_placed)
	{
		if (!a_facts.vehicle || (a_placed && a_facts.ridden)) {
			return VehicleKeep::kFree;
		}
		const float margin = a_placed ? 0.0f : VEHICLE_MARGIN;
		if (a_facts.ourRide && *a_facts.ourRide < VEHICLE_SAME_RIDE + margin) {
			return VehicleKeep::kOurRide;
		}
		if (a_facts.nearest && *a_facts.nearest < VEHICLE_CLEARANCE + margin) {
			return VehicleKeep::kInTheWay;
		}
		return VehicleKeep::kFree;
	}

	// Whether another living vehicle here counts against a friend's vehicle's copy (VehicleFacts::nearest): our own game's
	// always; another friend's copy only if it is placed and, for a copy placed already, only one under a lower spawn id,
	// so of two copies that drift together the one under the higher id goes and they never go for each other in turn.
	// Which copies a game holds differs between games with three players or more (each game holds no copy of its own
	// vehicle, which stands there as its own), so another game may keep a different one: this only keeps each game clear.
	// A dead one (a bird shot down, a_dead) is a wreck and never counts. Nor does another of the same friend's (a_sameOwner): both
	// stand that way in their game, so they are no two games' versions of one bird, and with the copy withheld a friend who
	// boards the second of two birds on one pad was not drawn at all.
	constexpr bool VehicleCounts(bool a_ownGame, bool a_otherPlaced, std::uint32_t a_otherId, std::uint32_t a_id, bool a_placed, bool a_dead = false, bool a_sameOwner = false)
	{
		if (a_dead || (a_sameOwner && !a_ownGame)) {
			return false;
		}
		if (a_ownGame) {
			return true;
		}
		return a_otherPlaced && a_otherId != a_id && (!a_placed || a_otherId < a_id);
	}

	// Whether a friend's spawn is a vehicle (VehicleFacts::vehicle). Spawns sees it in three places: the base their game
	// made it from, the base our copy is placed from, and our copy once placed. They need not agree: once the owner's roll
	// of a quest's bird is in, our copy is placed from the roll's original base, a leveled list, which shows no race and no
	// keyword. On the rig (2026-11-29) that made the friend's bird no vehicle while it had no copy here and a vehicle once
	// it had one: placed, gone a second later by these rules, placed again, every 2 s of the flight (51 and 61 copies gone
	// in 6 minutes, none ever drawn). So any one of the three is enough, and once one has shown it the spawn stays a
	// vehicle while it lasts: the rule that takes its copy away keeps holding the next one back.
	class VehicleKind
	{
	public:
		constexpr bool Saw(bool a_spawnBase, bool a_placeBase, bool a_copy)
		{
			known = known || a_spawnBase || a_placeBase || a_copy;
			return known;
		}

		[[nodiscard]] constexpr bool Known() const { return known; }

	private:
		bool known = false;
	};

	// What the game sees of one spawn, for Theirs::Decide.
	struct Facts
	{
		Spot                player;             // where our player is
		std::optional<Spot> owner;              // where its owner's stand-in last said it was (nothing: not heard from)
		bool                copyThere = false;  // our copy is still there (its handle resolves, not deleted)
		std::optional<Spot> copyAt;             // where it stands, while it is in a cell
		bool                copyLoaded = true;  // its 3D is in
		bool                baseOk = true;      // its base is an NPC we place copies of (not unique, not the player's)
		bool                waiting = false;    // its owner's roll of it is yet to come (NpcRoll::IDENTITY_WAIT): not placed yet
		// A runtime NPC of our own (no copy, no stand-in; alive), the same encounter's (StandsFor), stands within
		// NPC_SAME_SPOT of where their game has it: ours stands for it, and no copy is placed while it does (each game
		// fights its own instead of its own and a copy of the friend's on the same spot). Only for a copy about to be
		// placed: one placed already stays, whatever comes to stand beside it.
		bool                oursThere = false;
		// A vehicle's own rules (VehicleWhy): these do take a placed copy away.
		VehicleFacts        vehicle;
	};

	enum class Act
	{
		kNone,
		kPlace,    // place our copy now
		kDiscard,  // delete our copy (the record stays, unplaced, unless the spawn is over); an NPC's that lies dead is left as a corpse instead (Theirs::LeavesCorpse)
		kLost,     // our copy is gone from under us (a load, the engine): forget it, unplaced
		kForget,   // the spawn is over and no copy is left: drop the record
		kMove,     // a frame's copy: moved in place to where its owner's game has it now (DecideFrame)
		kAbandon,  // somebody here got into our copy of a frame: theirs now, neither moved nor deleted (DecideFrame)
	};

	// What the game sees of our copy of a friend's frame (a spawn whose base is a power armor frame), for DecideFrame.
	struct FrameFacts
	{
		bool                inView = false;     // where its owner's game has it is in the area our engine draws around our player
		// How long that spot has read out of view without a break, our copy placed (zero in view): it goes once this
		// reaches FrameShare::VIEW_GRACE, not at the first frame out.
		Clock::duration     outOfView{};
		bool                copyThere = false;  // our copy is still there (its handle resolves, not deleted)
		std::optional<Spot> copyAt;             // where it stands, while it is in a cell
		float               copyHeading = 0.0f;
		bool                copyLoaded = true;  // its 3D is in
		bool                occupied = false;   // somebody here is in our copy, or it is the frame our player left last
		bool                leaving = false;    // who is in it is being sent out of it, or just was (RemotePlayers::BeingSentOut)
		bool                baseOk = true;      // its base is a power armor frame here
		// Lent to our player (FrameLoans): the kit is in our copy, or they wear it. Neither moved, nor deleted, nor given up
		// to whoever is in it, until the loan is over (then it goes, and is placed again where the owner's game has it).
		bool                lent = false;
		// A frame our own game made, of that base and no copy of ours, stands where their game has theirs (within
		// FrameShare::SAME_SPOT): ours stands for it (two saves with a shared past hold the same frames). No copy beside it.
		bool                oursThere = false;
		// Where their game has it, a copy would stand in our player's way out of the frame a loaded save had them in, while
		// they are sent out of it (FrameLoans::KeepsClear): no copy there until they are out.
		bool                keptClear = false;
		// A placed one its player is in now (Spawns::PlacedSuit): it is on their stand-in. One made in play is over by then.
		bool                worn = false;
	};

	class Theirs
	{
	public:
		// Friends' spawns known at once: as many as the server holds.
		static constexpr std::size_t MAX = SpawnPlaces::InSession();
		// Of those, friends' plugin NPCs our game lacks (Spawns::Absent, under the reference's own id) at most: the rest is
		// friends' spawns', and a spawn that finds the book full takes the place of one of these with no copy placed.
		static constexpr std::size_t MAX_ABSENT = 64;

		struct Copy
		{
			Protocol::Spawn   spawn;
			Spot              at;                // where its owner's game has it now (its spawn, then its states)
			float             heading = 0.0f;
			std::uint32_t     local = 0;         // our copy, 0 while none is placed
			bool              dead = false;      // it died (in its owner's game, or ours by a believed kill)
			bool              gone = false;      // its owner's game let go of it (an owner of 0)
			int               tries = 0;         // placements that failed in a row
			Clock::time_point triedAt{};
			Clock::time_point placedAt{};       // when our copy was placed
			bool              taken = false;     // a frame: somebody here got into our copy, and it is theirs now
			std::optional<Spot> givenBack;       // a frame: where it was last given back from a loan (RETURN_HOLD)
			Clock::time_point givenBackAt{};
			// Our copy died here first (DiedHere), and when: a death of ours alone, which the session may not take (the server
			// drops one from a player who was not fighting it, and its owner's game runs it on). Cleared by a death its owner's
			// game sent (Died) or a raise (Raised).
			std::optional<Clock::time_point> diedHereAt;
			Clock::time_point                heardAt{};  // its owner's game's last state of it (Moved)
			// Nobody runs it (an owner of 0) since then, and our copy is kept meanwhile (Unrun, UNRUN_GRACE).
			std::optional<Clock::time_point> unrunAt;
		};

		// A friend's game shares one (a spawn id), or runs a plugin's NPC our game has no reference of (its own id: see
		// AbsentBase). False when it is ours (the server never grants one id twice, but a book can lag), from us, or the
		// book is full: for an absent one, MAX_ABSENT of them are booked or the book is; for a spawn, the book is and every
		// absent one in it has a copy placed (one with none is let go for it). One already known under the id is replaced:
		// the old one is over (Forget it first, after deleting its copy, if it had one: Find(id)->local).
		bool Add(const Protocol::Spawn& a_spawn, std::uint32_t a_localPlayer)
		{
			if (!Protocol::IsActorRef(a_spawn.refId) || a_spawn.playerId == 0 || a_spawn.playerId == a_localPlayer) {
				return false;
			}
			if (!copies.contains(a_spawn.refId)) {
				const bool absent = !Protocol::IsSpawnRef(a_spawn.refId) && !PlacedSuit(a_spawn);
				if (PlacedSuit(a_spawn) && SuitCount(a_spawn.playerId) >= Protocol::MAX_FRAME_USES) {
					return false;
				}
				if (absent && AbsentCount() >= MAX_ABSENT) {
					return false;
				}
				// The suits have places of their own beside MAX.
				const auto suits = static_cast<std::size_t>(std::ranges::count_if(copies, [](const auto& a_entry) { return PlacedSuit(a_entry.second.spawn); }));
				if (!PlacedSuit(a_spawn) && copies.size() - suits >= MAX && (absent || !LetGoUnplacedAbsent())) {
					return false;
				}
			}
			auto& copy = copies[a_spawn.refId];
			if (copy.local != 0) {
				byLocal.erase(copy.local);
			}
			copy = Copy{ .spawn = a_spawn, .at = { a_spawn.cell, a_spawn.worldspace, a_spawn.x, a_spawn.y, a_spawn.z }, .heading = a_spawn.heading };
			return true;
		}

		// Its owner's game says where it is now (a state). Not taken while it holds a return (HoldsReturn): sent before their
		// game heard of it.
		void Moved(std::uint32_t a_id, const Spot& a_at, float a_heading, Clock::time_point a_now)
		{
			const auto it = copies.find(a_id);
			if (it == copies.end() || HoldsReturn(it->second.givenBack, a_now - it->second.givenBackAt, a_at)) {
				return;
			}
			it->second.at = a_at;
			it->second.heading = a_heading;
			it->second.heardAt = a_now;
		}

		// A frame of a friend's was given back from a loan at a_at (kFrameReturned with a place, or our own return as we
		// send it): it stands there now, and our copy is placed there. False when we know no such spawn.
		bool GivenBack(std::uint32_t a_id, const Spot& a_at, float a_heading, Clock::time_point a_now)
		{
			const auto it = copies.find(a_id);
			if (it == copies.end()) {
				return false;
			}
			it->second.at = a_at;
			it->second.heading = a_heading;
			it->second.givenBack = a_at;
			it->second.givenBackAt = a_now;
			return true;
		}

		// Its owner's game shared it again under its id as a spawn of another kind (an encounter's actor whose encounter is
		// over, shared on plain: src/game/Encounters.h): the record takes the new kind, quest and alias, and our copy, if
		// one is placed, stays as it is. False when we know no such spawn.
		bool Rekind(std::uint32_t a_id, const Protocol::Spawn& a_spawn)
		{
			const auto it = copies.find(a_id);
			if (it == copies.end()) {
				return false;
			}
			it->second.spawn.kind = a_spawn.kind;
			it->second.spawn.quest = a_spawn.quest;
			it->second.spawn.alias = a_spawn.alias;
			return true;
		}

		// It died in its owner's game (a death that game or the session sent). Our copy to kill (0: none placed, or it was
		// known dead already). Never raised after this: a death of ours alone (DiedHere) is its owner's too now.
		std::uint32_t Died(std::uint32_t a_id)
		{
			const auto it = copies.find(a_id);
			if (it == copies.end()) {
				return 0;
			}
			it->second.diedHereAt.reset();
			return std::exchange(it->second.dead, true) ? 0 : it->second.local;
		}

		// Our copy died here first: no death of its owner's game's came for it. As Died (our copy, 0 when none is placed or
		// it was known dead already), and kept as a death of ours alone until the session takes it (an owner of 0: Gone) or
		// its owner's game sends one (Died): while neither comes and its owner's states do, it lives there
		// (HeardAliveAfterDeath).
		std::uint32_t DiedHere(std::uint32_t a_id, Clock::time_point a_now)
		{
			const auto it = copies.find(a_id);
			if (it == copies.end() || std::exchange(it->second.dead, true)) {
				return 0;
			}
			it->second.diedHereAt = a_now;
			return it->second.local;
		}

		// When its owner's game last sent a state of it, if that came after our copy died of a death of ours alone
		// (DiedHere) that the session has not taken (Gone) and its owner's game has not sent (Died): it lives there while
		// our copy lies dead (Spawns raises it: CopyRevive.h). Nothing otherwise, or with no copy of ours placed.
		[[nodiscard]] std::optional<Clock::time_point> HeardAliveAfterDeath(std::uint32_t a_id) const
		{
			const auto it = copies.find(a_id);
			if (it == copies.end()) {
				return std::nullopt;
			}
			const auto& copy = it->second;
			if (copy.local == 0 || !copy.dead || copy.gone || copy.unrunAt || !copy.diedHereAt || copy.heardAt <= *copy.diedHereAt) {
				return std::nullopt;
			}
			return copy.heardAt;
		}

		// Our copy was raised (HeardAliveAfterDeath): alive again, as its owner's game has it.
		void Raised(std::uint32_t a_id)
		{
			if (const auto it = copies.find(a_id); it != copies.end()) {
				it->second.dead = false;
				it->second.diedHereAt.reset();
			}
		}

		// Its owner's game let go of it, or nobody runs it any more (an owner of 0).
		void Gone(std::uint32_t a_id)
		{
			if (const auto it = copies.find(a_id); it != copies.end()) {
				it->second.gone = true;
				it->second.unrunAt.reset();
			}
		}

		// Nobody runs a friend's NPC our game has no reference of (an owner of 0 for an absent one). With no copy of ours
		// placed it is over at once, as Gone. A copy placed is kept for UNRUN_GRACE: its owner's game may have handed it
		// to ours, which cannot run it, and takes it back (RunAgain); EndGraces ends it when it does not.
		void Unrun(std::uint32_t a_id, Clock::time_point a_now)
		{
			const auto it = copies.find(a_id);
			if (it == copies.end() || it->second.gone) {
				return;
			}
			if (it->second.local == 0) {
				it->second.gone = true;
			} else if (!it->second.unrunAt) {
				it->second.unrunAt = a_now;
			}
		}

		// Its owner's game runs it again. True when that ended a wait (Unrun): our copy was kept through it.
		bool RunAgain(std::uint32_t a_id)
		{
			const auto it = copies.find(a_id);
			if (it == copies.end() || !it->second.unrunAt) {
				return false;
			}
			it->second.unrunAt.reset();
			return true;
		}

		// The ones nobody has run for UNRUN_GRACE are over (as Gone). How many.
		std::size_t EndGraces(Clock::time_point a_now)
		{
			std::size_t ended = 0;
			for (auto& [id, copy] : copies) {
				if (copy.unrunAt && a_now - *copy.unrunAt >= UNRUN_GRACE) {
					copy.unrunAt.reset();
					copy.gone = true;
					++ended;
				}
			}
			return ended;
		}

		[[nodiscard]] Act Decide(std::uint32_t a_id, const Facts& a_facts, Clock::time_point a_now) const
		{
			const auto it = copies.find(a_id);
			if (it == copies.end()) {
				return Act::kNone;
			}
			const auto& copy = it->second;
			if (copy.local != 0) {
				if (!a_facts.copyThere) {
					return Act::kLost;
				}
				if (copy.gone && !copy.dead) {
					return Act::kDiscard;
				}
				// Not loaded (its cell went: no 3D, past the wait for its first), or we left it behind: it goes. A corpse is ours
				// no longer either, but it is not deleted: Spawns hands it to our game as it lies (LeavesCorpse).
				const bool unloaded = !a_facts.copyLoaded && a_now - copy.placedAt >= LOAD_WAIT;
				if (!a_facts.copyAt || unloaded || !RemoteEdits::Within(RemoteEdits::Distance(*a_facts.copyAt, a_facts.player), KEEP_RANGE)) {
					return Act::kDiscard;
				}
				// A vehicle's copy our own ride answers, or one standing on or beside another vehicle (GitHub #693).
				if (!copy.dead && VehicleWhy(a_facts.vehicle, true) != VehicleKeep::kFree) {
					return Act::kDiscard;
				}
				return Act::kNone;
			}
			if (copy.gone || copy.dead) {
				return Act::kForget;
			}
			return WhyNotPlaced(a_id, a_facts, a_now) == Why::kPlace ? Act::kPlace : Act::kNone;
		}

		// Why a spawn that has no copy here is not placed now (kPlace: nothing stops it). The log says the lasting ones, so a
		// friend's enemy that never showed can be told from one placed beside us (Spawns::Frame).
		enum class Why : std::uint8_t
		{
			kPlace,         // nothing: Decide places it
			kHasCopy,       // a copy is placed already
			kOver,          // it died or its owner's game let it go
			kBaseNotOk,     // its base is not an NPC we place copies of (a unique one, or a stand-in's)
			kGaveUp,        // placing it failed PLACE_TRIES times
			kRetryWait,     // placing it failed lately: tried again in PLACE_RETRY
			kFarFromUs,     // where its owner's game has it is past PLACE_RANGE of our player, or in another place
			kOwnerUnheard,  // its owner's stand-in has not said where it is
			kOwnerFar,      // its owner's stand-in is past OWNER_RANGE of it, or in another place
			kRollWait,      // its owner's roll of it is yet to come (NpcRoll::IDENTITY_WAIT)
			kOursThere,     // a runtime NPC of our own stands where their game has it: ours stands for it (Facts::oursThere)
			kOurRide,       // a vehicle: the one our player rides, our own game's, is its answer (VehicleWhy)
			kInTheWay,      // a vehicle: it would stand on or beside another vehicle here (VehicleWhy)
			kTwinHeld,      // our own game's twin of it is here and cannot pair with it yet (Spawns' PairOrHold; never WhyNotPlaced's)
			kUnknown,       // no such spawn
		};

		[[nodiscard]] Why WhyNotPlaced(std::uint32_t a_id, const Facts& a_facts, Clock::time_point a_now) const
		{
			const auto it = copies.find(a_id);
			if (it == copies.end()) {
				return Why::kUnknown;
			}
			const auto& copy = it->second;
			if (copy.local != 0) {
				return Why::kHasCopy;
			}
			if (copy.gone || copy.dead) {
				return Why::kOver;
			}
			if (!a_facts.baseOk) {
				return Why::kBaseNotOk;
			}
			if (a_facts.oursThere) {
				return Why::kOursThere;
			}
			switch (VehicleWhy(a_facts.vehicle, false)) {
			case VehicleKeep::kOurRide:
				return Why::kOurRide;
			case VehicleKeep::kInTheWay:
				return Why::kInTheWay;
			case VehicleKeep::kFree:
				break;
			}
			if (copy.tries >= PLACE_TRIES) {
				return Why::kGaveUp;
			}
			if (copy.tries > 0 && a_now - copy.triedAt < PLACE_RETRY) {
				return Why::kRetryWait;
			}
			if (!RemoteEdits::Within(RemoteEdits::Distance(copy.at, a_facts.player), PLACE_RANGE)) {
				return Why::kFarFromUs;
			}
			if (!a_facts.owner) {
				return Why::kOwnerUnheard;
			}
			if (!RemoteEdits::Within(RemoteEdits::Distance(*a_facts.owner, copy.at), OWNER_RANGE)) {
				return Why::kOwnerFar;
			}
			return a_facts.waiting ? Why::kRollWait : Why::kPlace;
		}

		static constexpr std::string_view WhyName(Why a_why)
		{
			switch (a_why) {
			case Why::kPlace:
				return "nothing stops it";
			case Why::kHasCopy:
				return "placed";
			case Why::kOver:
				return "over";
			case Why::kBaseNotOk:
				return "its base is no NPC we place copies of (unique, or a stand-in's)";
			case Why::kGaveUp:
				return "placing it failed every time";
			case Why::kRetryWait:
				return "placing it failed lately";
			case Why::kFarFromUs:
				return "it is far from our player or in another place";
			case Why::kOwnerUnheard:
				return "its owner's stand-in has not said where it is";
			case Why::kOwnerFar:
				return "its owner's stand-in is far from it";
			case Why::kRollWait:
				return "waiting for its owner's roll of it";
			case Why::kOursThere:
				return "an NPC our own game made stands there and stands for it";
			case Why::kOurRide:
				return "the vehicle our player rides, our own game's, stands for it";
			case Why::kInTheWay:
				return "it would stand on or beside another vehicle here";
			case Why::kTwinHeld:
				return "held back for its twin, which our own game made";
			default:
				return "unknown";
			}
		}

		// A friend's frame, placed as a friend's parked one is (ArmorFrames::ChoosePark) rather than as an NPC: wherever its
		// owner is (their suit stands at home while they roam), while where it stands is in our sight. Moved in place when
		// its owner's game has it a little way off (the physics nudged it), placed again when it is far off or in another
		// place, gone once out of our sight (for FrameShare::VIEW_GRACE) or over. A frame never dies: one its owner's game let go of (worn, gone, left in
		// a cell since unloaded) is over, and shared afresh when it stands again. A copy somebody here got into (but one being
		// sent out of it again, RemotePlayers::BeingSentOut) is theirs from then on: neither moved nor deleted, and none placed
		// again while this spawn lasts. None while a frame of our own stands where their game has theirs (oursThere): ours
		// stands for it, and a copy placed before ours stood there goes.
		[[nodiscard]] Act DecideFrame(std::uint32_t a_id, const FrameFacts& a_facts, Clock::time_point a_now) const
		{
			const auto it = copies.find(a_id);
			if (it == copies.end()) {
				return Act::kNone;
			}
			const auto& copy = it->second;
			if (copy.local != 0) {
				// Lent to our player: held as it is, even while its handle does not resolve (a cell changing under them), since
				// a copy lost here would be placed again where its owner's game has the frame, beside the one worn. The loan
				// gives it back once it is gone for good, and its end drops it (Spawns::DropLentCopy).
				if (a_facts.lent) {
					return Act::kNone;
				}
				if (!a_facts.copyThere) {
					return Act::kLost;
				}
				if (a_facts.leaving) {
					return Act::kNone;  // still ours while they are on their way out, and until its 3D is back
				}
				if (a_facts.occupied) {
					return Act::kAbandon;
				}
				if (copy.gone || !a_facts.copyAt || a_facts.oursThere || a_facts.keptClear || a_facts.worn) {
					return Act::kDiscard;
				}
				if (!a_facts.inView && a_facts.outOfView >= FrameShare::VIEW_GRACE) {
					return Act::kDiscard;  // out of sight for good, not flickering at a cell's edge (VIEW_GRACE)
				}
				const float distance = RemoteEdits::Distance(*a_facts.copyAt, copy.at);  // NaN in another place
				if (!RemoteEdits::Within(distance, FrameShare::NUDGE_LIMIT)) {
					return Act::kDiscard;  // placed again where it stands now
				}
				if (!a_facts.copyLoaded) {
					return a_now - copy.placedAt >= LOAD_WAIT ? Act::kDiscard : Act::kNone;
				}
				if (!RemoteEdits::Within(distance, FrameShare::MOVED) || StandInHold::AngleBetween(a_facts.copyHeading, copy.heading) > FrameShare::TURNED) {
					return Act::kMove;
				}
				return Act::kNone;
			}
			if (copy.gone || copy.dead) {
				return Act::kForget;
			}
			if (copy.taken || !a_facts.baseOk || copy.tries >= PLACE_TRIES || (copy.tries > 0 && a_now - copy.triedAt < PLACE_RETRY)) {
				return Act::kNone;
			}
			return a_facts.inView && !a_facts.oursThere && !a_facts.keptClear && !a_facts.worn ? Act::kPlace : Act::kNone;
		}

		// Whether our copy of it stays as a corpse when we let go of it (Spawns hands it to our game with what lies on it,
		// and never deletes it): one placed whose death is the session's. Its owner's game or the session sent that death
		// (Died), or the session took the one our game reported (DiedHere, then an owner of 0: Gone). Never a death of ours
		// alone, which its owner's game may not have (ours is raised then: HeardAliveAfterDeath), nor one nobody runs for
		// the moment (Unrun), nor a living one. A copy deleted took what lay on it along: a friend's enemy's corpse, with the
		// weapons and armor on it, was gone from our game at its next save, as its cell unloaded, or KEEP_RANGE behind us.
		[[nodiscard]] bool LeavesCorpse(std::uint32_t a_id) const
		{
			const auto it = copies.find(a_id);
			if (it == copies.end()) {
				return false;
			}
			const auto& copy = it->second;
			return copy.local != 0 && copy.dead && !copy.taken && !copy.unrunAt && (!copy.diedHereAt || copy.gone);
		}

		// Somebody here got into our copy of a frame (DecideFrame's kAbandon): it is theirs, no copy of ours any more, and
		// none is placed again while this spawn lasts.
		void Taken(std::uint32_t a_id)
		{
			const auto it = copies.find(a_id);
			if (it == copies.end()) {
				return;
			}
			byLocal.erase(it->second.local);
			it->second.local = 0;
			it->second.taken = true;
		}

		// The spawn whose copy of ours stands for a frame a friend's status says they left parked (Protocol::ParkedFrame):
		// one of a_owner's, of that base, placed, which their game has within a_radius of that spot. 0 when none.
		[[nodiscard]] std::uint32_t FrameAt(std::uint32_t a_owner, std::uint32_t a_base, const Spot& a_spot, float a_radius) const
		{
			for (const auto& [id, copy] : copies) {
				if (copy.local != 0 && copy.spawn.playerId == a_owner && copy.spawn.base == a_base && !copy.gone &&
					RemoteEdits::Within(RemoteEdits::Distance(copy.at, a_spot), a_radius)) {
					return id;
				}
			}
			return 0;
		}

		// Our copy was placed (a_local), or placing it failed (0).
		void Placed(std::uint32_t a_id, std::uint32_t a_local, Clock::time_point a_now)
		{
			const auto it = copies.find(a_id);
			if (it == copies.end()) {
				return;
			}
			if (a_local == 0) {
				++it->second.tries;
				it->second.triedAt = a_now;
				return;
			}
			it->second.local = a_local;
			it->second.placedAt = a_now;
			it->second.tries = 0;
			byLocal[a_local] = a_id;
		}

		// Our copy is gone (deleted by us, or lost): the record stays, unplaced, unless the spawn is over.
		void Unplaced(std::uint32_t a_id)
		{
			const auto it = copies.find(a_id);
			if (it == copies.end()) {
				return;
			}
			if (it->second.local != 0) {
				byLocal.erase(it->second.local);
				it->second.local = 0;
			}
			if (it->second.gone || it->second.dead || it->second.unrunAt) {
				copies.erase(it);  // one nobody runs is not waited for with no copy (Unrun)
			}
		}

		void Forget(std::uint32_t a_id)
		{
			if (const auto it = copies.find(a_id); it != copies.end()) {
				byLocal.erase(it->second.local);
				copies.erase(it);
			}
		}

		[[nodiscard]] const Copy* Find(std::uint32_t a_id) const
		{
			const auto it = copies.find(a_id);
			return it != copies.end() ? &it->second : nullptr;
		}

		// Whether a friend's game shares a spawn under this id.
		[[nodiscard]] bool Knows(std::uint32_t a_id) const { return copies.contains(a_id); }

		// Our copy of the spawn, 0 if none is placed.
		[[nodiscard]] std::uint32_t LocalOf(std::uint32_t a_id) const
		{
			const auto it = copies.find(a_id);
			return it != copies.end() ? it->second.local : 0;
		}

		// The spawn our copy is of, 0 if it is no copy of ours.
		[[nodiscard]] std::uint32_t IdOf(std::uint32_t a_local) const
		{
			const auto it = byLocal.find(a_local);
			return it != byLocal.end() ? it->second : 0;
		}

		[[nodiscard]] std::vector<std::uint32_t> Ids() const
		{
			std::vector<std::uint32_t> ids;
			ids.reserve(copies.size());
			for (const auto& [id, copy] : copies) {
				ids.push_back(id);
			}
			return ids;
		}

		[[nodiscard]] std::size_t Size() const { return copies.size(); }
		[[nodiscard]] std::size_t PlacedCount() const { return byLocal.size(); }

		void Clear()
		{
			copies.clear();
			byLocal.clear();
		}

		// A friend's own suit a plugin placed (Spawns::PlacedSuit): under the reference's id as an absent NPC is, but no NPC,
		// and ours to have as well.
		static bool PlacedSuit(const Protocol::Spawn& a_spawn) { return !Protocol::IsSpawnRef(a_spawn.refId) && a_spawn.kind == Protocol::SpawnKind::kFrame; }

		// Whether the book holds such a suit under this id, never an absent NPC.
		[[nodiscard]] bool HoldsSuit(std::uint32_t a_id) const
		{
			const auto copy = Find(a_id);
			return copy && PlacedSuit(copy->spawn);
		}

		// Friends' plugin NPCs our game lacks in the book (Spawns::Absent: not under a spawn id).
		[[nodiscard]] std::size_t AbsentCount() const
		{
			return static_cast<std::size_t>(std::ranges::count_if(copies, [](const auto& a_entry) { return !Protocol::IsSpawnRef(a_entry.first) && !PlacedSuit(a_entry.second.spawn); }));
		}

		[[nodiscard]] std::size_t SuitCount(std::uint32_t a_owner) const
		{
			return static_cast<std::size_t>(std::ranges::count_if(copies, [&](const auto& a_entry) { return a_entry.second.spawn.playerId == a_owner && PlacedSuit(a_entry.second.spawn); }));
		}

	private:
		// Lets go of one absent NPC with no copy of ours placed, to make room for a friend's spawn. False when there is none.
		bool LetGoUnplacedAbsent()
		{
			const auto it = std::ranges::find_if(copies, [](const auto& a_entry) { return !Protocol::IsSpawnRef(a_entry.first) && !PlacedSuit(a_entry.second.spawn) && a_entry.second.local == 0; });
			if (it == copies.end()) {
				return false;
			}
			copies.erase(it);
			return true;
		}

		std::unordered_map<std::uint32_t, Copy>          copies;
		std::unordered_map<std::uint32_t, std::uint32_t> byLocal;  // our copy -> its spawn id
	};
}
