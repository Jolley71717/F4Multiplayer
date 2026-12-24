#pragma once

#include "Protocol.h"
#include "game/WorkshopMove.h"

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
		}

		[[nodiscard]] const Piece* Find(std::uint32_t a_ref) const
		{
			const auto it = pieces.find(a_ref);
			return it != pieces.end() ? &it->second : nullptr;
		}

		// The piece the answer to this number is about, taken out (none: no build of ours waits under it).
		std::optional<Piece> Take(std::uint32_t a_seq)
		{
			for (auto it = pieces.begin(); a_seq != 0 && it != pieces.end(); ++it) {
				if (it->second.seq == a_seq) {
					return Out(it);
				}
			}
			return std::nullopt;
		}

		// ...or that has this reference: gone, taken over or refused.
		std::optional<Piece> TakeRef(std::uint32_t a_ref)
		{
			const auto it = pieces.find(a_ref);
			return it != pieces.end() ? Out(it) : std::nullopt;
		}

		// Our player placed a piece whose ID one that waits had: that one is gone. Whether there was one.
		bool Replaced(std::uint32_t a_ref, std::uint32_t a_handle)
		{
			const auto it = pieces.find(a_ref);
			if (it == pieces.end() || it->second.handle == 0 || it->second.handle == a_handle) {
				return false;
			}
			pieces.erase(it);
			return true;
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
		void                      Clear() { pieces.clear(); }  // left for good, or another world

	private:
		std::optional<Piece> Out(std::map<std::uint32_t, Piece>::iterator a_it)
		{
			auto piece = std::move(a_it->second);
			pieces.erase(a_it);
			return piece;
		}

		std::map<std::uint32_t, Piece> pieces;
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
		kMove,     // ...and goes to the named place: another friend moved it
		kAdopt,    // becomes our copy of the host's piece
		kRemove,   // goes: another friend scrapped it
		kSayGone,  // this world lacks it: reported scrapped, so the server stops naming it (one that waits: nothing is built for it)
	};

	[[nodiscard]] inline bool AtSpot(const WorkshopMove::Transform& a_at, const Protocol::WaitingPiece& a_word)
	{
		const float dx = a_at.position[0] - a_word.position[0], dy = a_at.position[1] - a_word.position[1], dz = a_at.position[2] - a_word.position[2];
		return dx * dx + dy * dy + dz * dz <= SAME_SPOT * SAME_SPOT;
	}

	// a_known: this run of the game keeps the piece in its book, so it is the one meant wherever it stands.
	[[nodiscard]] inline Do OnWord(const Protocol::WaitingPiece& a_word, const Found& a_found, bool a_known)
	{
		if (!a_found.stands) {
			return Do::kSayGone;
		}
		if (a_found.copy || a_found.base != a_word.base || a_found.bench != a_word.workshop) {
			return Do::kNothing;
		}
		const bool atSpot = AtSpot(a_found.at, a_word);
		if (!a_known && !atSpot) {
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

	// a_stands: our piece stands still, and is that piece.
	[[nodiscard]] constexpr Do OnAnswer(Why a_why, bool a_stands)
	{
		if (a_why == Why::kApplied) {
			return a_stands ? Do::kAdopt : Do::kNothing;  // gone meanwhile: we reported it so, and the server sees to the host's
		}
		if (!a_stands) {
			return Do::kNothing;
		}
		// No such piece: another friend scrapped it while it waited. Anything else refuses the build: ours for good.
		return a_why == Why::kNoSuchPiece ? Do::kRemove : Do::kKeep;
	}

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
