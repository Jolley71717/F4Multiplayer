#pragma once

#include "Protocol.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

// Who moves a loose object right now (kReportObjectHold, kReportObjectRest): the server's book, game-free and tested
// (tests/MovedObjectsTests.cpp). One player at a time: the first to grab an object holds it until they let go, stop
// sending (HOLD_TIMEOUT) or leave; meanwhile anyone else's hold or rest of it is refused, and a refused grab is told who
// holds it, so that game lets go of its own copy. After a let-go the object's rest is still theirs to report while it
// flies and settles (FLIGHT), and for SETTLED after it came to rest: each game's physics moves it a little differently,
// and what the others' games then see of it is their own physics settling the copy just placed, not a move of theirs.
// A friend may grab it meanwhile (a broom handed over): from then on it is theirs. A rest refused for the mover's own is
// answered with theirs (Book::LastRest), so the refused game puts its copy where the session has the object, however
// its own physics moved it on after the mover's rest placed it.
namespace ObjectMovers
{
	using Clock = std::chrono::steady_clock;

	inline constexpr auto        HOLD_TIMEOUT = std::chrono::seconds(2);
	inline constexpr auto        FLIGHT = std::chrono::seconds(12);
	inline constexpr auto        SETTLED = std::chrono::seconds(3);
	inline constexpr std::size_t MAX_OBJECTS = 1024;  // objects being moved at once, in the whole session
	// Rests a player may report: a shelf knocked over at once, then a few a second.
	inline constexpr double REST_BURST = 24.0;
	inline constexpr double RESTS_PER_SECOND = 6.0;

	enum class Verdict : std::uint8_t
	{
		kRelay,    // pass it on to the others
		kRefused,  // another player moves it (a refused hold is answered with theirs: Book::Holder)
		kDropped,  // stale (an older hold than the let-go), or the book is full
	};

	template <class HoldMsg, class RestMsg>
	struct BasicMover
	{
		std::uint32_t                       playerId = 0;
		bool                                holding = false;
		std::uint32_t                       sequence = 0;  // their newest hold of it, or the let-go's
		Clock::time_point                   until{};       // theirs until then
		std::optional<HoldMsg>              lastHold;      // what a refused grab is told
		std::optional<RestMsg>              lastRest;      // where they said it rests (none while held or flying): what a refused rest is told
	};

	// The book for one kind of thing moved, by its two messages (Protocol::IsLetGo reads a RestMsg): loose objects' is Book
	// below, bodies' common/BodyMovers.h's.
	template <class HoldMsg, class RestMsg>
	class BasicBook
	{
	public:
		// a_player's hold of an object. The first grab wins: one another player still moves is refused.
		Verdict Hold(const HoldMsg& a_hold, std::uint32_t a_player, Clock::time_point a_now)
		{
			auto it = movers.find(a_hold.refId);
			if (it != movers.end() && it->second.playerId != a_player && a_now < it->second.until && it->second.holding) {
				return Verdict::kRefused;
			}
			if (it != movers.end() && it->second.playerId == a_player && a_now < it->second.until && !Newer(a_hold.sequence, it->second.sequence)) {
				return Verdict::kDropped;  // came after their let-go (unreliable, it can overtake it), or a repeat
			}
			if (it == movers.end()) {
				if (!Room(a_now)) {
					return Verdict::kDropped;
				}
				it = movers.emplace(a_hold.refId, BasicMover<HoldMsg, RestMsg>{}).first;
			}
			auto& mover = it->second;
			mover.playerId = a_player;
			mover.holding = true;
			mover.sequence = a_hold.sequence;
			mover.until = a_now + HOLD_TIMEOUT;
			mover.lastHold = a_hold;
			mover.lastHold->playerId = a_player;
			mover.lastRest.reset();
			return Verdict::kRelay;
		}

		// a_player let go of it, or says where it came to rest. Refused while another player moves it; a let-go only from
		// its holder.
		Verdict Rest(const RestMsg& a_rest, std::uint32_t a_player, Clock::time_point a_now)
		{
			auto it = movers.find(a_rest.refId);
			const bool theirs = it != movers.end() && a_now < it->second.until;
			if (theirs && it->second.playerId != a_player) {
				return Verdict::kRefused;
			}
			if (Protocol::IsLetGo(a_rest) && !(theirs && it->second.holding)) {
				return Verdict::kRefused;  // nobody let go of what they weren't holding
			}
			if (it == movers.end()) {
				if (!Room(a_now)) {
					return Verdict::kDropped;
				}
				it = movers.emplace(a_rest.refId, BasicMover<HoldMsg, RestMsg>{}).first;
			}
			auto& mover = it->second;
			mover.playerId = a_player;
			mover.holding = false;
			mover.lastHold.reset();
			if (Protocol::IsLetGo(a_rest)) {
				mover.sequence = a_rest.sequence;
				mover.until = a_now + FLIGHT;
				mover.lastRest.reset();
			} else {
				mover.until = a_now + SETTLED;
				mover.lastRest = a_rest;
				mover.lastRest->playerId = a_player;
			}
			return Verdict::kRelay;
		}

		// Who holds the object now, as their last hold of it says (for a refused grab), or none.
		[[nodiscard]] std::optional<HoldMsg> Holder(std::uint32_t a_ref, Clock::time_point a_now) const
		{
			const auto it = movers.find(a_ref);
			if (it == movers.end() || !it->second.holding || a_now >= it->second.until) {
				return std::nullopt;
			}
			return it->second.lastHold;
		}

		// Where the object's mover said it rests, while that rest is still theirs (for a refused rest), or none: not while
		// it is held or flies from a let-go (its rest is still to come).
		[[nodiscard]] std::optional<RestMsg> LastRest(std::uint32_t a_ref, Clock::time_point a_now) const
		{
			const auto it = movers.find(a_ref);
			if (it == movers.end() || a_now >= it->second.until) {
				return std::nullopt;
			}
			return it->second.lastRest;
		}

		// Who moves the object now (0: nobody).
		[[nodiscard]] std::uint32_t Owner(std::uint32_t a_ref, Clock::time_point a_now) const
		{
			const auto it = movers.find(a_ref);
			return it != movers.end() && a_now < it->second.until ? it->second.playerId : 0;
		}

		// A player left: what they moved is nobody's.
		void Leave(std::uint32_t a_player)
		{
			std::erase_if(movers, [&](const auto& a_entry) { return a_entry.second.playerId == a_player; });
		}

		void Prune(Clock::time_point a_now)
		{
			std::erase_if(movers, [&](const auto& a_entry) { return a_now >= a_entry.second.until; });
		}

		// It is no longer what it was (a body whose death ended): nobody moves it.
		void Forget(std::uint32_t a_ref) { movers.erase(a_ref); }

		void Clear() { movers.clear(); }

		[[nodiscard]] std::size_t Size() const { return movers.size(); }

	private:
		// Sequence numbers wrap: newer is up to half the range ahead.
		static bool Newer(std::uint32_t a_seq, std::uint32_t a_than)
		{
			return a_seq != a_than && static_cast<std::uint32_t>(a_seq - a_than) < 0x80000000u;
		}

		bool Room(Clock::time_point a_now)
		{
			if (movers.size() >= MAX_OBJECTS) {
				Prune(a_now);
			}
			return movers.size() < MAX_OBJECTS;
		}

		std::unordered_map<std::uint32_t, BasicMover<HoldMsg, RestMsg>> movers;
	};

	using Book = BasicBook<Protocol::ObjectHold, Protocol::ObjectRest>;

	inline constexpr std::size_t MAX_PLACES = 2048;  // objects whose rest the session keeps
	inline constexpr std::size_t MAX_PLACES_SHARE = MAX_PLACES / 4;

	// The objects one player's game may give a kept place to in a run, a_setting (Server::Options::maxObjectPlacesPerPlayer,
	// the server's --max-share) at most a quarter of what the session keeps (a_kept; MAX_PLACES_SHARE for MAX_PLACES): a
	// full Places forgets the place kept longest, so a share near a_kept would let one joiner's made-up objects push out
	// the host's.
	inline constexpr std::size_t PlacesShare(std::size_t a_setting, std::size_t a_kept = MAX_PLACES)
	{
		return std::min(a_setting, a_kept / 4);
	}

	// Where each object a player moved came to rest last (a rest the Book let through), kept with the session and saved
	// with it: a game that loads the object later (a friend arriving, a save loaded) is told it with the world state, so
	// every game has the object where the last mover left it. A let-go is not kept: its rest follows. A player who picks
	// the object up ends it (Forget). At most MAX_PLACES: past that the one moved longest ago is forgotten.
	template <class RestMsg>
	class BasicPlaces
	{
	public:
		explicit BasicPlaces(std::size_t a_max = MAX_PLACES) :
			max(a_max)
		{}

		void Rested(const RestMsg& a_rest)
		{
			if (Protocol::IsLetGo(a_rest) || max == 0) {
				return;
			}
			Forget(a_rest.refId);
			if (places.size() >= max) {
				places.erase(byAge.begin()->second);
				byAge.erase(byAge.begin());
			}
			auto kept = a_rest;
			kept.playerId = 0;  // the session's, as a catch-up names nobody
			kept.sequence = 0;
			places.emplace(a_rest.refId, Place{ next, kept });
			byAge.emplace(next++, a_rest.refId);
		}

		void Forget(std::uint32_t a_ref)
		{
			if (const auto it = places.find(a_ref); it != places.end()) {
				byAge.erase(it->second.age);
				places.erase(it);
			}
		}

		// Moved longest ago first.
		[[nodiscard]] std::vector<RestMsg> All() const
		{
			std::vector<RestMsg> out;
			out.reserve(byAge.size());
			for (const auto& [age, ref] : byAge) {
				out.push_back(places.at(ref).rest);
			}
			return out;
		}

		[[nodiscard]] const RestMsg* Find(std::uint32_t a_ref) const
		{
			const auto it = places.find(a_ref);
			return it == places.end() ? nullptr : &it->second.rest;
		}

		[[nodiscard]] std::size_t Size() const { return places.size(); }

		void Clear()
		{
			places.clear();
			byAge.clear();
		}

	private:
		struct Place
		{
			std::uint64_t        age = 0;
			RestMsg       rest;
		};

		std::size_t                              max;
		std::uint64_t                            next = 0;
		std::unordered_map<std::uint32_t, Place> places;
		std::map<std::uint64_t, std::uint32_t>   byAge;  // age -> object
	};

	using Places = BasicPlaces<Protocol::ObjectRest>;
}
