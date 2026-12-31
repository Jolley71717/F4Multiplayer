#pragma once

#include "Protocol.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <map>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

// What friends asked for at the host's settlements while the host was somewhere else (Server.cpp's handleWorkshopRequest),
// kept until the host's game has the settlement loaded and does it. Kept free of the game and the network so it can be
// tested (tests/WaitingBuildsTests.cpp).
//
// The host's game answers a request at a settlement it hasn't loaded with kBenchNotLoaded. Up to 0.37 that was the end of it:
// the friend's piece stayed the friend's own, an edit of the host's piece was lost. Now the server keeps the request, tells
// the friend it waits (kWaits), and asks the host's game again every few seconds, one thing at a time at each settlement,
// until it is done. No message says that a settlement is loaded: the host's game says kBenchNotLoaded too of a loaded
// settlement whose piece has no 3D yet, so only asking tells. A link that drops, a crash or a load of the host's game is
// nothing special either: what wasn't answered is asked again, under the same number.
//
// The numbers: a friend's game counts its requests from 1 again each time it starts, so two of them can have one number. A
// request that waits goes to the host's game under a number of the server's own (Protocol::WAITING_SEQ and up; saved with
// the session, never used twice), by which that game answers a repeat, and knows that it waited.
//
// A build that waits stands in the friend's world as a piece of their own, reported as one, so every game knows it by who
// built it and its reference there. That is how a wire's end or an edit names it (WorkshopRequest::builder, toBuilder).
namespace WaitingBuilds
{
	using Clock = std::chrono::steady_clock;
	using Why = Protocol::WorkshopAnswer::Why;
	using Request = Protocol::WorkshopRequest;
	namespace Op = Protocol::WorkshopRequestOp;
	using namespace std::chrono_literals;

	inline constexpr auto        PACE = 250ms;         // at one settlement, from an answer to the next request
	inline constexpr auto        PROBE = 5s;           // ...after one that said the settlement (or the piece) isn't loaded
	inline constexpr auto        RETRY = 12s;          // the same request again: past PROBE, so others get their turn between
	inline constexpr auto        ANSWER_WAIT = 30s;    // no answer in this long (the host's game loads, or lost it): asked again. Past SharedWorkshop::MODEL_WAIT
	inline constexpr int         MAX_MISSES = 10;      // not loaded, or no answer, so often with the host near, or with others done there meanwhile: refused for good
	inline constexpr std::size_t MAX_WAITING = 4000;   // in the session
	inline constexpr std::size_t MAX_AT_BENCH = 1000;  // at one settlement
	inline constexpr std::size_t MAX_OWED = 4000;
	inline constexpr std::size_t MAX_REMEMBERED = 1024;

	// Settlers' jobs, supply lines and moves don't wait: they are asked of settlers who stand there now.
	[[nodiscard]] constexpr bool CanWait(std::uint8_t a_op) { return a_op <= Op::kRepair; }

	// About where a piece stood, and no other place.
	[[nodiscard]] constexpr bool Near(const std::array<float, 3>& a_one, const std::array<float, 3>& a_other)
	{
		const float dx = a_one[0] - a_other[0], dy = a_one[1] - a_other[1], dz = a_one[2] - a_other[2];
		return dx * dx + dy * dy + dz * dz <= 16.0f * 16.0f;
	}

	// Angles as a request may have them. A piece's report may have any; whole turns more or less are the same angle.
	[[nodiscard]] inline std::array<float, 3> RequestAngles(std::array<float, 3> a_angles)
	{
		for (auto& angle : a_angles) {
			if (std::abs(angle) > Protocol::MAX_REQUEST_ANGLE) {
				angle = std::remainder(angle, 2.0f * std::numbers::pi_v<float>);
			}
		}
		return a_angles;
	}

	// A piece a friend built: whose, their reference, and the world it is in (WorkshopItem::character; 0 not known).
	struct Piece
	{
		std::uint32_t player = 0;  // 0: a piece of the host's
		std::uint32_t ref = 0;
		std::uint64_t character = 0;

		[[nodiscard]] constexpr bool Is(const Piece& a_other) const
		{
			return ref == a_other.ref && player == a_other.player && (character == 0 || a_other.character == 0 || character == a_other.character);
		}
	};

	// Who asked: the link they asked over (0: none now) and the number their game gave it.
	struct Asker
	{
		std::uint32_t player = 0;
		std::uint64_t link = 0;
		std::uint32_t seq = 0;
	};

	struct Entry
	{
		Request           request;   // as the host's game is asked it: its number the server's; a build's place as it stands now
		Request           original;  // as the friend asked, for a repeat after their link failed
		Asker             asker;
		Piece             piece;           // a build: the friend's own piece
		Piece             from, to;        // an edit's target (from), a wire's ends
		bool              gone = false;    // a build somebody scrapped since: made and scrapped by the host's game, its builder told
		bool              sent = false;    // asked of the host's game, not answered yet
		bool              mayHaveRun = false;  // asked once and never answered
		Clock::time_point sentAt{};
		Clock::time_point nextAt{};
		int               misses = 0;
		std::uint64_t     doneThen = 0;  // the settlement's `done` at its last miss

		[[nodiscard]] bool IsBuild() const { return request.op == Op::kBuild; }
	};

	// A build the host's game made, or another friend scrapped, while its builder was away or back in another run of their game:
	// told to them until their game says their own piece is gone (taken over: it reports it scrapped), or their world lacks it.
	struct Owed
	{
		Piece                piece;
		std::uint32_t        workshop = 0;
		std::uint32_t        base = 0;
		std::array<float, 3> position{};
		std::array<float, 3> rotation{};
		std::uint32_t        made = 0;      // the host's piece (0: it waits still)
		bool                 gone = false;  // another friend scrapped it meanwhile: theirs goes, nothing comes for it
	};

	// What the server has to say or do after a change here.
	struct Out
	{
		struct Tell
		{
			Asker         asker;
			std::uint8_t  op = 0;
			Why           why = Why::kApplied;
			std::uint32_t workshop = 0;
			std::uint32_t ref = 0;
		};

		// The host's own piece as everybody but the host should see it for now (a scrap, a store or a move that waits), or as it
		// is again (`undone`: that was refused).
		struct Shown
		{
			std::uint32_t        ref = 0;
			std::uint8_t         op = Op::kMove;
			std::array<float, 3> position{};
			std::array<float, 3> rotation{};
			bool                 undone = false;
		};

		// A friend's waiting piece that another friend moved.
		struct Moved
		{
			Piece                piece;
			std::array<float, 3> position{};
			std::array<float, 3> rotation{};
		};

		std::vector<Tell>  tells;
		std::vector<Owed>  owed;       // a build made or scrapped, for a builder who can't be answered (Owe)
		std::vector<Piece> withdrawn;  // a friend's piece that is no longer theirs to report
		std::vector<Shown> shown;
		std::vector<Moved> moved;
	};

	enum class Taken : std::uint8_t
	{
		kWaits,    // kept (or was already); told
		kRefused,  // answered with a refusal
		kFull,     // no room: the caller answers as before
	};

	class Book
	{
	public:
		// A request, and as it came from the friend (a_original: the caller may have named the host's piece for the friend's since;
		// a repeat comes as the first did), its ends found by the caller (a_from, a_to: player 0 for the host's own pieces),
		// allowed and within the pace. a_piece: a build's own piece in the friend's world.
		Taken Take(const Request& a_request, const Request& a_original, const Asker& a_asker, const Piece& a_piece, Piece a_from, Piece a_to, Clock::time_point a_now, Out& a_out)
		{
			if (Repeated(a_original, a_asker, a_out)) {
				return Taken::kWaits;
			}
			const auto refuse = [&] {
				a_out.tells.push_back({ a_asker, a_request.op, Why::kNoSuchPiece, a_request.workshop, 0 });
				return Taken::kRefused;
			};
			const bool build = a_request.op == Op::kBuild;
			const bool wire = a_request.op == Op::kWire;
			Settle(a_from);
			Settle(a_to);
			if ((!build && !Names(a_from)) || (wire && !Names(a_to))) {
				return refuse();
			}
			if (build && a_piece.ref != 0 && FindBuild(a_piece) != entries.end()) {
				return Taken::kFull;  // that piece waits already, for another request: it can't be told apart
			}
			if (a_request.op == Op::kMove) {
				if (const auto build_ = FindBuild(a_from); build_ != entries.end() && !build_->sent && !build_->mayHaveRun) {
					// (One the host's game may have made is never asked otherwise under its number: it would be made twice.)
					build_->request.position = a_request.position;
					build_->request.rotation = a_request.rotation;
					a_out.moved.push_back({ build_->piece, a_request.position, a_request.rotation });
					Finish(a_original, a_asker, Why::kApplied, a_from.ref, a_out);
					return Taken::kWaits;
				}
				// The last move of a piece is the one that counts: it takes the earlier one's place in the order.
				const auto earlier = std::ranges::find_if(entries, [&](const Entry& a_entry) { return a_entry.request.op == Op::kMove && !a_entry.sent && a_entry.from.Is(a_from); });
				if (earlier != entries.end()) {
					Finish(earlier->original, earlier->asker, Why::kApplied, a_from.ref, a_out);
					earlier->request.position = a_request.position;
					earlier->request.rotation = a_request.rotation;
					earlier->request.playerId = a_asker.player;
					CopyAsked(earlier->request, a_request);
					earlier->original = a_original;
					earlier->asker = a_asker;
					ShowEdit(*earlier, false, a_out);
					TellWaits(*earlier, a_out);
					return Taken::kWaits;
				}
			}
			if (entries.size() >= MAX_WAITING || At(a_request.workshop) >= MAX_AT_BENCH) {
				return Taken::kFull;
			}
			if (TakesAway(a_request.op)) {
				if (const auto it = FindBuild(a_from); it != entries.end()) {
					// Another friend's scrap of a build that waits: the host's game makes it and scraps it, so what it is worth lands in
					// the host's workbench. For everybody here it is gone now, its builder's own piece too.
					it->gone = true;
					a_out.withdrawn.push_back(it->piece);
					a_out.owed.push_back({ it->piece, it->request.workshop, it->request.base, it->request.position, it->request.rotation, 0, true });
					Finish(it->original, it->asker, Why::kNoSuchPiece, 0, a_out);
				}
				// Nothing else is done to it first: a move or a repair of it, a wire to it.
				DropAll([&](const Entry& a_entry) { return !a_entry.sent && !a_entry.IsBuild() && (a_entry.from.Is(a_from) || (a_entry.request.op == Op::kWire && a_entry.to.Is(a_from))); }, a_out);
			}
			Entry entry;
			entry.request = a_request;
			entry.request.playerId = a_asker.player;
			entry.request.seq = Number();
			entry.original = a_original;
			entry.asker = a_asker;
			entry.piece = build ? a_piece : Piece{};
			entry.from = a_from;
			entry.to = a_to;
			entry.nextAt = a_now;
			entry.doneThen = benches[a_request.workshop].done;
			entries.push_back(entry);
			ShowEdit(entries.back(), false, a_out);
			TellWaits(entries.back(), a_out);
			return Taken::kWaits;
		}

		// Whether a request asks for something that already waits here, or was answered while its asker's link was down: told so
		// again. By its number and everything in it (another run of their game numbers anew).
		bool Repeated(const Request& a_request, const Asker& a_asker, Out& a_out)
		{
			for (auto& entry : entries) {
				if (entry.asker.player == a_asker.player && entry.asker.seq == a_asker.seq && Same(entry.original, a_request)) {
					entry.asker.link = a_asker.link;
					if (entry.gone) {
						a_out.tells.push_back({ a_asker, a_request.op, Why::kNoSuchPiece, a_request.workshop, 0 });
					} else {
						TellWaits(entry, a_out);
					}
					return true;
				}
			}
			const auto it = std::ranges::find_if(finished, [&](const Finished& a_entry) { return a_entry.player == a_asker.player && Same(a_entry.request, a_request); });
			if (it != finished.end()) {
				a_out.tells.push_back({ a_asker, a_request.op, it->why, a_request.workshop, it->ref });
				return true;
			}
			// A build made already whose answer isn't remembered (the server started again since): its piece is still owed to them.
			const auto theirs = std::ranges::find_if(owed, [&](const Owed& a_owed) {
				return a_request.op == Op::kBuild && a_request.target != 0 && a_owed.made != 0 && a_owed.piece.player == a_asker.player && a_owed.piece.ref == a_request.target &&
				       a_owed.workshop == a_request.workshop && a_owed.base == a_request.base && Near(a_owed.position, a_request.position);
			});
			if (theirs == owed.end()) {
				return false;
			}
			a_out.tells.push_back({ a_asker, a_request.op, Why::kApplied, a_request.workshop, theirs->made });
			return true;
		}

		// Whether a request must go behind what waits: an end of it is a build that waits, or a piece something waits to be done
		// to. Anything else may pass: a friend who builds beside the host doesn't feel the list.
		[[nodiscard]] bool MustWait(std::uint8_t a_op, Piece a_from, Piece a_to) const
		{
			if (a_op == Op::kBuild || !CanWait(a_op)) {
				return false;
			}
			Settle(a_from);
			Settle(a_to);
			return std::ranges::any_of(entries, [&](const Entry& a_entry) { return Touches(a_entry, a_from) || (a_op == Op::kWire && Touches(a_entry, a_to)); });
		}

		// A friend's piece the host's game made since is the host's piece: named so from here on.
		void Settle(Piece& a_piece) const
		{
			if (a_piece.player == 0) {
				return;
			}
			const auto it = std::ranges::find_if(made, [&](const auto& a_entry) { return a_entry.first.Is(a_piece); });
			if (it != made.end()) {
				a_piece = { 0, it->second, 0 };
			}
		}

		// The requests to send to the host's game now: one at a time at each settlement, in the order asked, but one that isn't
		// loaded lets those that don't depend on it go on.
		// One never answered goes behind the others like one that isn't loaded, and is given up (a_out) after as many rounds in
		// which others were done there.
		[[nodiscard]] std::vector<Request> Next(Clock::time_point a_now, Out& a_out)
		{
			std::vector<Request>       out;
			std::vector<std::uint32_t> never;
			for (auto& entry : entries) {
				if (entry.sent && a_now - entry.sentAt >= ANSWER_WAIT) {
					entry.sent = false;
					entry.mayHaveRun = true;
					entry.nextAt = a_now + RETRY;
					const auto done = benches[entry.request.workshop].done;
					entry.misses += done != entry.doneThen ? 1 : 0;
					entry.doneThen = done;
					if (entry.misses >= MAX_MISSES) {
						never.push_back(entry.request.seq);
					}
				}
			}
			for (const auto number : never) {
				if (const auto it = std::ranges::find_if(entries, [&](const Entry& a_entry) { return a_entry.request.seq == number; }); it != entries.end()) {
					Refused(it, Why::kBenchNotLoaded, 0, a_out);
				}
			}
			// Nor is one ever asked that isn't a request: the host's game couldn't read it, and would never answer.
			std::vector<std::uint32_t> unsound;
			for (const auto& entry : entries) {
				if (!Protocol::IsValid(entry.request)) {
					unsound.push_back(entry.request.seq);
				}
			}
			for (const auto number : unsound) {
				if (const auto it = std::ranges::find_if(entries, [&](const Entry& a_entry) { return a_entry.request.seq == number; }); it != entries.end()) {
					Refused(it, Why::kNoSuchPiece, 0, a_out);
				}
			}
			std::map<std::uint32_t, bool> taken;
			for (const auto& entry : entries) {
				taken[entry.request.workshop] |= entry.sent;
			}
			for (std::size_t i = 0; i < entries.size(); ++i) {
				auto& entry = entries[i];
				auto& busy = taken[entry.request.workshop];
				if (busy || entry.nextAt > a_now || benches[entry.request.workshop].nextAt > a_now || Blocked(i)) {
					continue;
				}
				busy = true;
				entry.sent = true;
				entry.sentAt = a_now;
				out.push_back(entry.request);
			}
			return out;
		}

		// The host's game answered. a_hostNear: its player stands where that settlement should be loaded.
		void Answered(std::uint32_t a_number, Why a_why, std::uint32_t a_ref, bool a_hostNear, Clock::time_point a_now, Out& a_out)
		{
			const auto it = std::ranges::find_if(entries, [&](const Entry& a_entry) { return a_entry.request.seq == a_number; });
			if (it == entries.end()) {
				return;  // answered twice (asked again, and both came)
			}
			auto& bench = benches[it->request.workshop];
			it->sent = false;
			bench.nextAt = a_now + PACE;
			switch (a_why) {
			case Why::kBenchNotLoaded:
				it->nextAt = a_now + RETRY;
				if (a_hostNear || bench.done != it->doneThen) {
					++it->misses;
				}
				it->doneThen = bench.done;
				bench.nextAt = a_now + PROBE;
				if (it->misses < MAX_MISSES) {
					return;
				}
				break;
			case Why::kBenchUnopened:  // the host opens that workshop once: told on their screen
			case Why::kOff:            // the host's game is between two worlds
			case Why::kHostAway:
				it->nextAt = a_now + RETRY;
				bench.nextAt = a_now + PROBE;
				return;
			case Why::kHostBusy:
			case Why::kPieceBusy:
				it->nextAt = a_now + RETRY;
				return;
			default:
				break;
			}
			if (a_why != Why::kBenchNotLoaded) {
				++bench.done;
			}
			const auto op = it->request.op;
			// Asked, never answered and asked again: what it asks for may stand already.
			if ((it->mayHaveRun && TakesAway(op) && a_why == Why::kNoSuchPiece) || (op == Op::kWire && a_why == Why::kAlreadyWired)) {
				a_why = Why::kApplied;
				a_ref = it->request.target;
			}
			if (a_why == Why::kApplied) {
				Applied(it, a_ref, a_out);
			} else {
				Refused(it, a_why, a_ref, a_out);
			}
		}

		// The host's game left, or crashed: what it was asked is asked again when it is back, under the same number.
		void HostGone()
		{
			for (auto& entry : entries) {
				entry.mayHaveRun |= std::exchange(entry.sent, false);
				entry.nextAt = {};
			}
			for (auto& [workshop, bench] : benches) {
				bench.nextAt = {};
			}
		}

		// Somebody's own game reported a piece of theirs moved, or as it stood all along. Whether a_out has something to do.
		bool Moved(const Piece& a_piece, std::uint32_t a_base, const std::array<float, 3>& a_position, const std::array<float, 3>& a_angles, float a_scale, Clock::time_point a_now, Out& a_out)
		{
			const auto rotation = RequestAngles(a_angles);
			const auto it = FindBuild(a_piece);
			if (it == entries.end() || it->gone || it->request.base != a_base) {
				return false;
			}
			if (it->sent || it->mayHaveRun) {
				// The host's game has it, or may have made it: moved there once it is made.
				if (it->request.position == a_position && it->request.rotation == rotation) {
					return false;
				}
				auto move = OwnEdit(*it, Op::kMove);
				move.position = a_position;
				move.rotation = rotation;
				if (!IsValid(move)) {
					return false;
				}
				Take(move, move, { a_piece.player, 0, move.seq }, {}, it->piece, {}, a_now, a_out);
				return true;
			}
			auto request = it->request;
			request.position = a_position;
			request.rotation = rotation;
			request.scale = std::clamp(a_scale, Protocol::MIN_REQUEST_SCALE, Protocol::MAX_REQUEST_SCALE);
			if (!IsValid(request)) {
				return false;
			}
			it->request = request;
			return true;
		}

		// ...or scrapped, stored or gone from their world: they have what it cost back, so nothing is built for it. Whether the
		// piece was one the server had to tell them of.
		bool Lost(const Piece& a_piece, Clock::time_point a_now, Out& a_out)
		{
			const bool told = std::erase_if(owed, [&](const Owed& a_owed) { return a_owed.piece.Is(a_piece); }) != 0;
			const auto it = FindBuild(a_piece);
			if (it != entries.end() && !it->gone && (it->sent || it->mayHaveRun)) {
				// The host's game has it, or may have made it: scrapped there once it is made.
				const auto scrap = OwnEdit(*it, Op::kScrap);
				Take(scrap, scrap, { a_piece.player, 0, scrap.seq }, {}, it->piece, {}, a_now, a_out);
				a_out.owed.clear();  // their own is gone already
				return true;
			}
			if (it != entries.end() && !it->gone) {
				const auto piece = it->piece;
				entries.erase(it);
				DropAll([&](const Entry& a_entry) { return a_entry.from.Is(piece) || a_entry.to.Is(piece); }, a_out);
				return true;
			}
			return told;
		}

		// Whose world a player plays is known now.
		void Tag(std::uint32_t a_player, std::uint64_t a_link, std::uint64_t a_character)
		{
			const auto tag = [&](Piece& a_piece) {
				if (a_piece.player == a_player && a_piece.ref != 0 && a_piece.character == 0) {
					a_piece.character = a_character;
				}
			};
			for (auto& entry : entries) {
				if (entry.IsBuild() && entry.asker.link == a_link) {
					tag(entry.piece);
				}
			}
		}

		// What a player who is back is told of the pieces in their world: those that wait (made 0), which their game leaves
		// standing, and those the host's game made (made: its piece), which their game takes over.
		[[nodiscard]] std::vector<Owed> For(std::uint32_t a_player, std::uint64_t a_character) const
		{
			std::vector<Owed> out;
			const auto        theirs = [&](const Piece& a_piece) { return a_piece.ref != 0 && a_piece.player == a_player && a_character != 0 && a_piece.character == a_character; };
			for (const auto& entry : entries) {
				if (entry.IsBuild() && !entry.gone && theirs(entry.piece)) {
					out.push_back({ entry.piece, entry.request.workshop, entry.request.base, entry.request.position, entry.request.rotation, 0 });
				}
			}
			std::ranges::copy_if(owed, std::back_inserter(out), [&](const Owed& a_owed) { return theirs(a_owed.piece); });
			return out;
		}

		// The piece the host's game made of a_piece, its builder not told so far (0: none).
		[[nodiscard]] const Owed* OwedOf(const Piece& a_piece) const
		{
			const auto it = std::ranges::find_if(owed, [&](const Owed& a_owed) { return a_owed.piece.Is(a_piece); });
			return it != owed.end() ? &*it : nullptr;
		}

		// What waits to be done to a piece of the host's that others are shown already (none once the host's game is asked).
		[[nodiscard]] std::optional<Out::Shown> ShownOf(std::uint32_t a_ref) const
		{
			std::optional<Out::Shown> shown;
			for (const auto& entry : entries) {
				if (entry.from.player == 0 && entry.from.ref == a_ref && Shows(entry.request.op)) {
					shown = { a_ref, entry.request.op, entry.request.position, entry.request.rotation, false };
					if (TakesAway(entry.request.op)) {
						break;
					}
				}
			}
			return shown;
		}

		[[nodiscard]] bool Asked(std::uint32_t a_ref) const
		{
			return std::ranges::any_of(entries, [&](const Entry& a_entry) { return a_entry.sent && a_entry.from.player == 0 && a_entry.from.ref == a_ref; });
		}

		[[nodiscard]] const Entry* Find(std::uint32_t a_number) const
		{
			const auto it = std::ranges::find_if(entries, [&](const Entry& a_entry) { return a_entry.request.seq == a_number; });
			return it != entries.end() ? &*it : nullptr;
		}

		[[nodiscard]] std::size_t At(std::uint32_t a_workshop) const
		{
			return static_cast<std::size_t>(std::ranges::count_if(entries, [&](const Entry& a_entry) { return a_entry.request.workshop == a_workshop; }));
		}

		[[nodiscard]] const std::deque<Entry>& Entries() const { return entries; }
		[[nodiscard]] const std::vector<Owed>& AllOwed() const { return owed; }
		[[nodiscard]] std::uint32_t            LastNumber() const { return lastNumber; }

		// From the session's file. One asked and never answered then may have run. What was asked of a waiting build that isn't
		// there (its entry couldn't be read) goes, and so does a scrapped build whose scrap isn't. How many went.
		std::size_t Restore(std::uint32_t a_lastNumber, std::vector<Entry> a_entries, std::vector<Owed> a_owed)
		{
			Clear();
			lastNumber = a_lastNumber;
			std::size_t left = 0;
			for (auto& entry : a_entries) {
				const auto missing = [&](const Piece& a_piece) { return a_piece.player != 0 && FindBuild(a_piece) == entries.end(); };
				if (missing(entry.from) || missing(entry.to)) {
					++left;
					continue;
				}
				entry.mayHaveRun |= std::exchange(entry.sent, false);
				entry.asker.link = 0;
				entries.push_back(std::move(entry));
			}
			for (auto it = entries.begin(); it != entries.end();) {
				const auto scrapped = [&](const Entry& a_entry) { return TakesAway(a_entry.request.op) && a_entry.from.Is(it->piece); };
				if (it->gone && std::ranges::none_of(entries, scrapped)) {
					it = entries.erase(it);
					++left;
				} else {
					++it;
				}
			}
			owed = std::move(a_owed);
			for (const auto& entry : owed) {
				if (entry.made != 0) {
					made.emplace_back(entry.piece, entry.made);  // others may name it by its builder still
				}
			}
			return left;
		}

		void Clear()
		{
			entries.clear();
			owed.clear();
			made.clear();
			finished.clear();
			benches.clear();
			lastNumber = 0;
		}

	private:
		struct Bench
		{
			Clock::time_point nextAt{};
			std::uint64_t     done = 0;  // answered for good there
		};

		struct Finished
		{
			std::uint32_t player = 0;
			Request       request;
			Why           why = Why::kApplied;
			std::uint32_t ref = 0;
		};

		using Iterator = std::deque<Entry>::iterator;

		[[nodiscard]] static constexpr bool TakesAway(std::uint8_t a_op) { return a_op == Op::kScrap || a_op == Op::kStore; }
		[[nodiscard]] static constexpr bool Shows(std::uint8_t a_op) { return TakesAway(a_op) || a_op == Op::kMove; }

		// The same request: everything the friend's game said (where they stood is the server's own note, and changes).
		[[nodiscard]] static bool Same(Request a_one, const Request& a_other)
		{
			CopyAsked(a_one, a_other);
			a_one.playerId = a_other.playerId;
			return a_one == a_other;
		}

		static void CopyAsked(Request& a_to, const Request& a_from)
		{
			a_to.askedCell = a_from.askedCell;
			a_to.askedWorldspace = a_from.askedWorldspace;
			a_to.askedAt = a_from.askedAt;
		}

		// What a builder did to their own piece, as a request of theirs: a number no other of these has.
		[[nodiscard]] Request OwnEdit(const Entry& a_build, std::uint8_t a_op) const
		{
			auto out = Request{ .seq = (std::max)((lastNumber + 1) & ~Protocol::WAITING_SEQ, 1u), .op = a_op, .workshop = a_build.request.workshop, .target = a_build.piece.ref, .builder = a_build.piece.player };
			CopyAsked(out, a_build.request);
			return out;
		}

		std::uint32_t Number()
		{
			lastNumber = (lastNumber + 1) & ~Protocol::WAITING_SEQ;
			return Protocol::WAITING_SEQ | lastNumber;
		}

		[[nodiscard]] Iterator FindBuild(const Piece& a_piece)
		{
			return a_piece.player == 0 ? entries.end() : std::ranges::find_if(entries, [&](const Entry& a_entry) { return a_entry.IsBuild() && a_entry.piece.Is(a_piece); });
		}

		// Whether an end is a piece something can still be asked of: a build that waits, or a piece of the host's that nothing
		// waits to take away.
		[[nodiscard]] bool Names(const Piece& a_piece)
		{
			if (a_piece.player != 0) {
				const auto it = FindBuild(a_piece);
				return it != entries.end() && !it->gone;
			}
			return a_piece.ref != 0 && std::ranges::none_of(entries, [&](const Entry& a_entry) { return TakesAway(a_entry.request.op) && a_entry.from.Is(a_piece); });
		}

		[[nodiscard]] static bool Touches(const Entry& a_entry, const Piece& a_piece)
		{
			return (a_entry.IsBuild() && a_entry.piece.ref != 0 && a_entry.piece.Is(a_piece)) || (a_entry.from.ref != 0 && a_entry.from.Is(a_piece)) ||
			       (a_entry.to.ref != 0 && a_entry.to.Is(a_piece));
		}

		// Something asked before it, still waiting, is about a piece of its own.
		[[nodiscard]] bool Blocked(std::size_t a_index) const
		{
			const auto& entry = entries[a_index];
			for (std::size_t i = 0; i < a_index; ++i) {
				if ((entry.from.ref != 0 && Touches(entries[i], entry.from)) || (entry.to.ref != 0 && Touches(entries[i], entry.to))) {
					return true;
				}
			}
			return false;
		}

		static void TellWaits(const Entry& a_entry, Out& a_out) { a_out.tells.push_back({ a_entry.asker, a_entry.request.op, Why::kWaits, a_entry.request.workshop, 0 }); }

		// Answered for good, and remembered for an asker whose link is down.
		void Finish(const Request& a_request, const Asker& a_asker, Why a_why, std::uint32_t a_ref, Out& a_out)
		{
			a_out.tells.push_back({ a_asker, a_request.op, a_why, a_request.workshop, a_ref });
			finished.push_back({ a_asker.player, a_request, a_why, a_ref });
			if (finished.size() > MAX_REMEMBERED) {
				finished.pop_front();
			}
		}

		void ShowEdit(const Entry& a_entry, bool a_undone, Out& a_out) const
		{
			if (a_entry.from.player == 0 && a_entry.from.ref != 0 && Shows(a_entry.request.op)) {
				a_out.shown.push_back({ a_entry.from.ref, a_entry.request.op, a_entry.request.position, a_entry.request.rotation, a_undone });
			}
		}

		// Takes out what can't be done any more, each asker told.
		template <class Which>
		void DropAll(Which&& a_which, Out& a_out)
		{
			for (auto it = entries.begin(); it != entries.end();) {
				if (a_which(std::as_const(*it))) {
					Finish(it->original, it->asker, Why::kNoSuchPiece, 0, a_out);
					it = entries.erase(it);
				} else {
					++it;
				}
			}
		}

		void Applied(Iterator a_it, std::uint32_t a_ref, Out& a_out)
		{
			const auto entry = *a_it;
			entries.erase(a_it);
			if (!entry.IsBuild()) {
				Finish(entry.original, entry.asker, Why::kApplied, a_ref, a_out);
				return;
			}
			if (entry.piece.ref != 0) {
				// Whatever names the friend's piece means the host's from here on.
				std::erase_if(made, [&](const auto& a_entry) { return a_entry.first.Is(entry.piece); });
				made.emplace_back(entry.piece, a_ref);
				if (made.size() > MAX_REMEMBERED) {
					made.pop_front();
				}
				for (auto& later : entries) {
					if (later.from.Is(entry.piece)) {
						later.from = { 0, a_ref, 0 };
						(later.request.op == Op::kWire ? later.request.wireFrom : later.request.target) = a_ref;
						later.request.builder = 0;
					}
					if (later.to.Is(entry.piece)) {
						later.to = { 0, a_ref, 0 };
						later.request.wireTo = a_ref;
						later.request.toBuilder = 0;
					}
				}
				// A wire whose ends became the same piece, say: nothing can do it any more.
				DropAll([](const Entry& a_entry) { return !Protocol::IsValid(a_entry.request); }, a_out);
			}
			if (entry.gone) {
				return;  // its builder was told as it was scrapped
			}
			Finish(entry.original, entry.asker, Why::kApplied, a_ref, a_out);
			if (entry.piece.ref != 0) {
				a_out.owed.push_back({ entry.piece, entry.request.workshop, entry.request.base, entry.request.position, entry.request.rotation, a_ref });
			}
		}

		void Refused(Iterator a_it, Why a_why, std::uint32_t a_ref, Out& a_out)
		{
			const auto entry = *a_it;
			entries.erase(a_it);
			if (entry.gone) {
				// Scrapped before it was ever built: gone either way.
				for (auto it = entries.begin(); it != entries.end();) {
					if (it->from.Is(entry.piece) && TakesAway(it->request.op)) {
						Finish(it->original, it->asker, Why::kApplied, entry.piece.ref, a_out);
						it = entries.erase(it);
					} else {
						++it;
					}
				}
				return;
			}
			ShowEdit(entry, true, a_out);
			Finish(entry.original, entry.asker, a_why, a_ref, a_out);
			if (entry.IsBuild() && entry.piece.ref != 0) {
				DropAll([&](const Entry& a_entry) { return a_entry.from.Is(entry.piece) || a_entry.to.Is(entry.piece); }, a_out);
			}
		}

	public:
		// A build the server couldn't tell its builder of (they aren't here under the link they asked over): owed to them.
		void Owe(const Owed& a_owed)
		{
			std::erase_if(owed, [&](const Owed& a_entry) { return a_entry.piece.Is(a_owed.piece); });
			if (owed.size() >= MAX_OWED) {
				owed.erase(owed.begin());
			}
			owed.push_back(a_owed);
		}

		// Their world gives the reference to a new piece.
		void Forget(const Piece& a_piece)
		{
			std::erase_if(owed, [&](const Owed& a_owed) { return a_owed.piece.Is(a_piece); });
			std::erase_if(made, [&](const auto& a_entry) { return a_entry.first.Is(a_piece); });
		}

	private:
		std::deque<Entry>                                entries;  // in the order asked
		std::vector<Owed>                                owed;
		std::deque<std::pair<Piece, std::uint32_t>>      made;      // friends' pieces the host's game made, the latest last
		std::deque<Finished>                             finished;  // the latest answers
		std::map<std::uint32_t, Bench>                   benches;
		std::uint32_t                                    lastNumber = 0;
	};
}
