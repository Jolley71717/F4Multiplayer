#pragma once

#include "Protocol.h"
#include "game/WorkshopAudit.h"
#include "game/WorkshopMove.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

// A friend's own pieces at the host's settlements that wait for the host's game (the server's half: common/WaitingBuilds.h):
// what the friend's game keeps of them, and what it does with each word of the server's. No game code, so it can be tested
// (tests/WaitingOwnTests.cpp).
//
// Told that a build waits (kWaits), the friend's game keeps the piece standing and reports it as its own; there is no end to
// that wait, unlike the one for an answer (SharedWorkshop::ANSWER_WAIT). Two ways the end comes: the late answer to the
// request's number, or, in another run of the game, a word that names the piece by its reference (kWaitingPieces). The
// reference alone proves nothing then: the player may have loaded a save from before the build, in which something else has
// it. So a piece the game didn't keep itself is only taken for the one meant if it is of that object and stands at that place.
namespace WaitingOwn
{
	using Why = Protocol::WorkshopAnswer::Why;
	using State = Protocol::WaitingPiece::State;

	// How far from the named place a piece may stand and be the one meant: what the server allows too (WaitingBuilds::Near).
	inline constexpr float SAME_SPOT = 16.0f;

	struct Piece
	{
		std::uint32_t                            ref = 0;
		std::uint32_t                            bench = 0;
		std::uint32_t                            base = 0;
		std::uint32_t                            handle = 0;  // its reference's (0: not known): another may have its ID once it is gone
		std::uint32_t                            seq = 0;     // our request's number (0: from an earlier run of the game)
		std::optional<Protocol::WorkshopRequest> asked;       // as it was sent: asked again so after a link failure
		std::array<float, 3>                     at{};        // where it stood when last seen
	};

	// The pieces that wait, by reference.
	class Book
	{
	public:
		// A piece waits: one we asked for (kWaits), or one the server names. One known already keeps what it was asked with.
		void Keep(const Piece& a_piece)
		{
			if (a_piece.ref == 0) {
				return;
			}
			const auto it = pieces.find(a_piece.ref);
			if (it == pieces.end() || a_piece.seq != 0) {
				pieces.insert_or_assign(a_piece.ref, a_piece);
			}
			if (a_piece.seq != 0) {
				numbers.insert_or_assign(a_piece.seq, a_piece.ref);
			}
		}

		[[nodiscard]] const Piece* Find(std::uint32_t a_ref) const
		{
			const auto it = pieces.find(a_ref);
			return it != pieces.end() ? &it->second : nullptr;
		}

		// The piece the answer to this number is about, taken out (none: no build of ours waits under it). A piece the server
		// named after a load is still found by the number it was asked with.
		std::optional<Piece> Take(std::uint32_t a_seq)
		{
			const auto number = numbers.extract(a_seq);
			return number.empty() ? std::nullopt : TakeRef(number.mapped());
		}

		[[nodiscard]] const Piece* FindNumber(std::uint32_t a_seq) const
		{
			const auto it = numbers.find(a_seq);
			return it != numbers.end() ? Find(it->second) : nullptr;
		}

		// The reference of the piece a request of ours was about, whether this world is known to have it or not.
		[[nodiscard]] std::optional<std::uint32_t> RefOf(std::uint32_t a_seq) const
		{
			const auto it = numbers.find(a_seq);
			return it != numbers.end() ? std::optional{ it->second } : std::nullopt;
		}

		// ...or that has this reference: gone, taken over or refused.
		std::optional<Piece> TakeRef(std::uint32_t a_ref)
		{
			const auto it = pieces.find(a_ref);
			if (it == pieces.end()) {
				return std::nullopt;
			}
			auto piece = std::move(it->second);
			pieces.erase(it);
			std::erase_if(numbers, [&](const auto& a_entry) { return a_entry.second == a_ref; });
			return piece;
		}

		// Our player placed a piece whose ID one that waits had: that one is gone, and is taken out.
		std::optional<Piece> Replaced(std::uint32_t a_ref, std::uint32_t a_handle)
		{
			const auto it = pieces.find(a_ref);
			if (it == pieces.end() || it->second.handle == 0 || it->second.handle == a_handle) {
				return std::nullopt;
			}
			return TakeRef(a_ref);
		}

		// After a link failure and the next welcome: what to ask again as it was, so that the server answers over the new link.
		// (An earlier run's pieces need no asking: the server names them once it knows whose world this is.)
		[[nodiscard]] std::vector<Protocol::WorkshopRequest> Again() const
		{
			std::map<std::uint32_t, Protocol::WorkshopRequest> bySeq;  // in the order they were asked
			for (const auto& [ref, piece] : pieces) {
				if (piece.seq != 0 && piece.asked) {
					bySeq.emplace(piece.seq, *piece.asked);
				}
			}
			std::vector<Protocol::WorkshopRequest> out;
			for (const auto& [seq, request] : bySeq) {
				out.push_back(request);
			}
			return out;
		}

		[[nodiscard]] std::size_t Size() const { return pieces.size(); }

		// Where the piece stands now, and its handle: another once its cell was loaded again.
		void Seen(std::uint32_t a_ref, const std::array<float, 3>& a_at, std::uint32_t a_handle)
		{
			if (const auto it = pieces.find(a_ref); it != pieces.end()) {
				it->second.at = a_at;
				it->second.handle = a_handle;
			}
		}

		// The next of them to look at, at most a_count, taking turns (a_cursor: where the last look ended).
		[[nodiscard]] std::vector<Piece> Some(std::uint32_t& a_cursor, std::size_t a_count) const
		{
			std::vector<Piece> out;
			auto               it = pieces.lower_bound(a_cursor);
			while (out.size() < (std::min)(a_count, pieces.size())) {
				if (it == pieces.end()) {
					it = pieces.begin();
				}
				out.push_back(it->second);
				++it;
			}
			a_cursor = it != pieces.end() ? it->first : 0;
			return out;
		}

		[[nodiscard]] bool AnyAt(std::uint32_t a_bench) const
		{
			return std::ranges::any_of(pieces, [&](const auto& a_entry) { return a_entry.second.bench == a_bench; });
		}

		// A save was loaded: which of them this world has, the server says (kWaitingPieces). Its answers still come by number.
		void Loaded() { pieces.clear(); }

		void Clear()  // left for good
		{
			pieces.clear();
			numbers.clear();
		}

	private:
		std::map<std::uint32_t, Piece>         pieces;
		std::map<std::uint32_t, std::uint32_t> numbers;  // our requests' numbers, each with its piece's reference
	};

	// ---- The server's word of a piece (kWaitingPieces) -----------------------------------------------------

	// What this world has under the piece's reference.
	struct Found
	{
		bool                    stands = false;  // a reference, neither deleted nor switched off
		bool                    copy = false;    // ...that is a copy of somebody's piece (taken over already)
		std::uint32_t           base = 0;
		std::uint32_t           bench = 0;  // the workbench it is linked to
		WorkshopMove::Transform at{};
	};

	enum class Do : std::uint8_t
	{
		kNothing,  // something else has the reference in this world, or it was taken over already
		kKeep,     // stays standing as ours, not put away with the pieces from before the session
		kMove,     // ...and belongs at the named place: another friend moved it (no friend can today: they edit the host's pieces alone)
		kAdopt,    // becomes our copy of the host's piece
		kRemove,   // goes: another friend scrapped it
		kSayGone,  // this world lacks it: reported scrapped, so the server stops naming it (one that waits: nothing is built for it)
	};

	[[nodiscard]] inline bool AtSpot(const WorkshopMove::Transform& a_at, const Protocol::WaitingPiece& a_word)
	{
		const float dx = a_at.position[0] - a_word.position[0], dy = a_at.position[1] - a_word.position[1], dz = a_at.position[2] - a_word.position[2];
		return dx * dx + dy * dy + dz * dz <= SAME_SPOT * SAME_SPOT;
	}

	// Whether the reference in this world is a piece like the one the server names: its object, at its workbench, and nobody's copy.
	[[nodiscard]] constexpr bool LikeIt(const Protocol::WaitingPiece& a_word, const Found& a_found)
	{
		return a_found.stands && !a_found.copy && a_found.base == a_word.base && a_found.bench == a_word.workshop;
	}

	// ...and is the one, for all this world can tell: it stands at the named place too.
	[[nodiscard]] inline bool IsMeant(const Protocol::WaitingPiece& a_word, const Found& a_found)
	{
		return LikeIt(a_word, a_found) && AtSpot(a_found.at, a_word);
	}

	// Every piece the server named that is here goes into the book before anything is done to one of them. What stands on a
	// piece, a wire to it and the player's putting it down elsewhere are all judged by whether it waits, and until the word of it
	// is acted on, one from an earlier run would pass for the player's own for good. a_look: what this world has under the
	// word's reference, with its handle (none: nothing loaded).
	template <class Words, class Look>
	void Recognise(Book& a_book, const Words& a_words, Look&& a_look)
	{
		for (const Protocol::WaitingPiece& word : a_words) {
			const std::optional<std::pair<Found, std::uint32_t>> here = a_look(word);
			if (!here) {
				continue;
			}
			const auto& [found, handle] = *here;
			const std::array<float, 3> at = std::to_array(found.at.position);
			if (a_book.Find(word.refId)) {
				if (LikeIt(word, found)) {
					a_book.Seen(word.refId, at, handle);
				}
			} else if (IsMeant(word, found)) {
				a_book.Keep({ word.refId, word.workshop, word.base, handle, 0, std::nullopt, at });
			}
		}
	}

	// a_known: this run of the game keeps the piece in its book, so it is the one meant wherever it stands.
	[[nodiscard]] inline Do OnWord(const Protocol::WaitingPiece& a_word, const Found& a_found, bool a_known)
	{
		if (!a_found.stands) {
			return Do::kSayGone;
		}
		if (a_known ? !LikeIt(a_word, a_found) : !IsMeant(a_word, a_found)) {
			return Do::kNothing;
		}
		switch (a_word.state) {
		case State::kWaits: {
			WorkshopMove::Transform to = a_found.at;
			for (std::size_t i = 0; i < 3; ++i) {
				to.position[i] = a_word.position[i];
				to.rotation[i] = a_word.rotation[i];
			}
			// (Not known: near enough to be it, and ours by our own save: it stays as our save has it.)
			return a_known && !WorkshopMove::Same(a_found.at, to) ? Do::kMove : Do::kKeep;
		}
		case State::kMade:
			return Do::kAdopt;
		case State::kGone:
			return Do::kRemove;
		}
		return Do::kNothing;
	}

	// ---- The late answer to a build that waited --------------------------------------------------------------

	// Whether the late answer waits for our piece to be here: taken over or gone, it is something done to the reference, and the
	// player may be towns away by the time the host's game builds (a reference is in memory only with its cell). Kept as a word
	// (OnWord) until then. Any other answer leaves the piece ours for good, and is only said.
	[[nodiscard]] constexpr std::optional<State> WordOf(Why a_why)
	{
		if (a_why == Why::kApplied) {
			return State::kMade;
		}
		return a_why == Why::kNoSuchPiece ? std::optional{ State::kGone } : std::nullopt;  // no such piece: another friend scrapped it
	}

	// An answer to a build asked again (after a link failure) that isn't about the build: it still waits at the server, which
	// says how it ended when it does (kWaitingPieces, should it have lost the link it was asked on).
	[[nodiscard]] constexpr bool StillWaits(Why a_why)
	{
		return a_why == Why::kWaits || a_why == Why::kHostAway || a_why == Why::kOff || a_why == Why::kNotAllowed;
	}

	// The answer to a build whose piece the server has named after a load, but that isn't loaded here yet: the word becomes the
	// answer's. False: refused, so there is nothing left to do to it.
	[[nodiscard]] inline bool Answer(Protocol::WaitingPiece& a_word, Why a_why, std::uint32_t a_made)
	{
		if (StillWaits(a_why)) {
			return true;
		}
		const auto state = WordOf(a_why);
		if (!state) {
			return false;
		}
		a_word.state = *state;
		a_word.made = *state == State::kMade ? a_made : 0;
		return true;
	}

	// ---- A piece that went without a word ------------------------------------------------------------------

	// A piece that stood on another goes with it, and the game tells of no scrap of it. So those that wait are looked at in turn;
	// what the audit's rules call gone (WorkshopAudit.h: not merely not loaded) is reported, or the host's game would build it.
	class Absence
	{
	public:
		// a_now: the audit's time. True once it is gone, and then forgotten here.
		[[nodiscard]] bool Gone(std::uint32_t a_ref, WorkshopAudit::Seen a_seen, WorkshopAudit::Duration a_now)
		{
			using WorkshopAudit::Seen;
			if (a_seen == Seen::kStands || a_seen == Seen::kUnseen) {
				looks.erase(a_ref);
				return false;
			}
			auto& look = looks.try_emplace(a_ref, Look{ a_seen, a_now, 0 }).first->second;
			if (look.seen != a_seen) {
				look = { a_seen, a_now, 0 };
			}
			++look.count;
			const bool gone = a_seen == Seen::kGone ? look.count >= WorkshopAudit::GONE_LOOKS : look.count >= WorkshopAudit::CONFIRM_LOOKS && a_now - look.since >= WorkshopAudit::CONFIRM;
			if (gone) {
				looks.erase(a_ref);
			}
			return gone;
		}

		void Clear() { looks.clear(); }

	private:
		struct Look
		{
			WorkshopAudit::Seen     seen;
			WorkshopAudit::Duration since;
			int                     count;
		};
		std::map<std::uint32_t, Look> looks;
	};

	// ---- What the player is told ------------------------------------------------------------------------------

	// "It waits for the host" is said once at a settlement, not at each wall of a house; again only after everything that
	// waited there was settled.
	class Notices
	{
	public:
		[[nodiscard]] bool SayWaits(std::uint32_t a_bench) { return said.insert(a_bench).second; }
		void               Settled(std::uint32_t a_bench) { said.erase(a_bench); }
		void               Clear() { said.clear(); }

	private:
		std::set<std::uint32_t> said;
	};
}
