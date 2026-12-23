#pragma once

#include "Protocol.h"
#include "game/UsedIds.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <map>
#include <optional>
#include <utility>
#include <vector>

// A move or a scrap of a settlement piece made around a link failure (specs/tla/README.md, WorkshopMoves finding 2). The
// engine tells of one once, so a report that never reached the server was never made again, and the piece stood in one place
// in its mover's world and in another in everyone else's, for good. Two kinds are lost:
//
// - one made while the link is down in a session (its game rejoining),
// - one sent within RESEND_WINDOW before our game noticed the failure: the server may have dropped the link before.
//
// Both are kept, the last of each piece, and sent once the session's building has come after the welcome (CatchUp), unless
// it says that someone else moved or scrapped the piece since we last heard of it: then theirs stands and our piece follows
// it. The server takes a report again without harm: a move to where the piece is kept already, or a scrap of one gone.
//
// What the session said of each piece last (Heard) is also what a request of the host's game is checked against before it is
// asked again (Unchanged): a scrap, a store, a move or a repair asked as the link failed may have run already, its answer
// lost, or the piece's ID may be another's by now. Kept free of the game so it can be tested.
namespace WorkshopResend
{
	using Clock = std::chrono::steady_clock;

	inline constexpr auto        RESEND_WINDOW = std::chrono::seconds(60);   // (LinkOutbox: each end gives up after 20 s of silence)
	inline constexpr auto        LONGEST_AWAY = std::chrono::minutes(5);     // down longer, our player was playing alone
	inline constexpr auto        CATCH_UP_QUIET = std::chrono::seconds(10);  // no word that the building is all here: this long after its last
	inline constexpr std::size_t MAX_KEPT = 8192;                            // (SendPacer::WORKSHOP_QUEUED)
	inline constexpr std::size_t MAX_HEARD = 65536;

	// The same word on a piece: what became of it, as what, and where it stands.
	[[nodiscard]] inline bool SameWord(const Protocol::WorkshopItem& a_one, const Protocol::WorkshopItem& a_other)
	{
		return a_one.op == a_other.op && a_one.base == a_other.base && a_one.playerId == a_other.playerId && std::ranges::equal(a_one.position, a_other.position) &&
		       std::ranges::equal(a_one.rotation, a_other.rotation) && a_one.scale == a_other.scale;
	}

	// The session's word on a piece of the world is our own report of it, told back to us after a welcome (the server keeps such a
	// piece under nobody's name): never someone else's change.
	[[nodiscard]] inline bool OwnWord(const Protocol::WorkshopItem& a_word, std::uint32_t a_us)
	{
		return a_us != 0 && a_word.playerId == a_us && Protocol::IsShareableRef(a_word.refId);
	}

	// ---- What the session last said of each piece -----------------------------------------------------------------

	class Heard
	{
	public:
		void Note(const Protocol::WorkshopItem& a_item)
		{
			const auto key = KeyOf(a_item.playerId, a_item.refId);
			if (a_item.op == Protocol::WorkshopOp::kScrapped && key.first != 0) {
				words.erase(key);  // a built piece gone: nothing is said of it any more
				return;
			}
			if (const auto it = words.find(key); it != words.end()) {
				it->second = { a_item, round };
			} else if (words.size() < MAX_HEARD) {
				words.emplace(key, Word{ a_item, round });
			}
		}

		[[nodiscard]] std::optional<Protocol::WorkshopItem> Of(std::uint32_t a_player, std::uint32_t a_ref) const
		{
			const auto it = words.find(KeyOf(a_player, a_ref));
			return it != words.end() ? std::optional{ it->second.item } : std::nullopt;
		}

		// Welcomed again: the session says all it keeps anew.
		void Again() { ++round; }

		// It has: what it said nothing of is kept no longer.
		void Done()
		{
			std::erase_if(words, [&](const auto& a_word) { return a_word.second.round != round; });
		}

		// Whether a piece, known as a_then when something was asked of it, stands so still by all the session has said since the
		// welcome. A piece of the world may go unsaid (nobody moved it), or be said as we (a_us) moved it last ourselves: nobody
		// else changed it since, and what we asked of it we asked after.
		[[nodiscard]] bool Unchanged(std::uint32_t a_us, std::uint32_t a_player, std::uint32_t a_ref, const std::optional<Protocol::WorkshopItem>& a_then) const
		{
			const auto it = words.find(KeyOf(a_player, a_ref));
			if (it == words.end() || it->second.round != round) {
				return Protocol::IsShareableRef(a_ref);
			}
			const auto& item = it->second.item;
			return item.op != Protocol::WorkshopOp::kScrapped && (OwnWord(item, a_us) || (a_then && SameWord(*a_then, item)));
		}

		void Clear() { words.clear(); }

		[[nodiscard]] std::size_t Size() const { return words.size(); }

	private:
		// A piece of the world is one piece, whoever moved it last.
		[[nodiscard]] static std::pair<std::uint32_t, std::uint32_t> KeyOf(std::uint32_t a_player, std::uint32_t a_ref)
		{
			return { Protocol::IsShareableRef(a_ref) ? 0 : a_player, a_ref };
		}

		struct Word
		{
			Protocol::WorkshopItem item;
			std::uint32_t          round = 0;
		};

		std::map<std::pair<std::uint32_t, std::uint32_t>, Word> words;
		std::uint32_t                                           round = 0;
	};

	// ---- Our own reports -------------------------------------------------------------------------------------------

	struct Report
	{
		Protocol::WorkshopItem item;
		UsedIds::Reference     ref;  // whose report it is: its ID may be another piece's once it is gone
	};

	enum class Newer
	{
		kNone,    // nothing of ours waits: the word is taken as ever
		kOurs,    // what we knew already as we moved or scrapped it: older than ours, and not taken
		kTheirs,  // someone else's since: ours is dropped, and theirs taken
	};

	class Reports
	{
	public:
		// Went to the server now.
		void Sent(const Report& a_report, Clock::time_point a_now)
		{
			while (!recent.empty() && (a_now - recent.front().second >= RESEND_WINDOW || recent.size() >= MAX_KEPT)) {
				recent.pop_front();
			}
			recent.emplace_back(a_report, a_now);
			std::erase_if(kept, [&](const Report& a_entry) { return a_entry.ref == a_report.ref; });  // newer than the one kept
		}

		// The link failed, our game noticing now: what went in the window before is kept.
		void LinkLost(Clock::time_point a_now)
		{
			for (const auto& [report, at] : std::exchange(recent, {})) {
				if (a_now - at < RESEND_WINDOW) {
					Keep(report);
				}
			}
		}

		// Made while the link is down (or never sent before it went): the last of each piece. Another piece's under the same ID
		// stays ahead of it, so the server hears of the one's end before the other's place.
		void Keep(const Report& a_report)
		{
			std::erase_if(kept, [&](const Report& a_entry) { return a_entry.ref == a_report.ref; });
			if (kept.size() < MAX_KEPT) {
				kept.push_back(a_report);
			}
		}

		// A word on a piece came, a_known what we had last heard of it, a_us our player ID. Only a piece of the world is another's
		// to move or scrap: a built one is its builder's alone. Our own word, told back, is older than what we kept: that is the
		// last we did with the piece.
		Newer Arrived(const Protocol::WorkshopItem& a_word, const std::optional<Protocol::WorkshopItem>& a_known, std::uint32_t a_us)
		{
			if (!Protocol::IsShareableRef(a_word.refId)) {
				return Newer::kNone;
			}
			const auto ours = std::ranges::find(kept, a_word.refId, [](const Report& a_entry) { return a_entry.ref.id; });
			if (ours == kept.end()) {
				return Newer::kNone;
			}
			if (OwnWord(a_word, a_us) || (a_word.op != Protocol::WorkshopOp::kScrapped && a_known && SameWord(*a_known, a_word))) {
				return Newer::kOurs;
			}
			kept.erase(ours);
			return Newer::kTheirs;
		}

		// To send now, in the order they were made.
		[[nodiscard]] std::vector<Report> Take() { return std::exchange(kept, {}); }

		void Clear()
		{
			recent.clear();
			kept.clear();
		}

		[[nodiscard]] std::size_t Kept() const { return kept.size(); }

	private:
		std::deque<std::pair<Report, Clock::time_point>> recent;  // sent, oldest first
		std::vector<Report>                              kept;
	};

	// ---- When the session's building is all here ------------------------------------------------------------------
	// The server sends it with the welcome, and what lies about (kDropList) once our record came after that: on one ordered
	// link, the list's last part says the building is in.

	class CatchUp
	{
	public:
		void Welcomed(Clock::time_point a_now)
		{
			waiting = true;
			told = false;
			last = a_now;
		}

		void Item(Clock::time_point a_now) { last = a_now; }
		void Told() { told = true; }

		// Whether it is in: said once a welcome.
		bool Done(Clock::time_point a_now)
		{
			if (!waiting || (!told && a_now - last < CATCH_UP_QUIET)) {
				return false;
			}
			waiting = false;
			return true;
		}

		void Clear() { waiting = false; }

	private:
		bool              waiting = false;
		bool              told = false;
		Clock::time_point last{};
	};
}
