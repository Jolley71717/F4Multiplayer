#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Who last used each power armor frame a plugin placed: the server's book. Such a frame is one reference with the same id in
// every game, so each player's save can hold it as their own suit, with their own pieces on it. One game runs it for the session,
// and up to 0.46.0 a joiner's game took it by claiming the last suit its save knew: the host's own suit, worn or parked since,
// then went to where the joiner's save had left theirs. The book settles that by who used it last: a use a player makes now
// (they got in or out, or put a piece on) always counts, and one a save remembers only against what the session knows.
// A user is known by their hello identity, so the book outlasts a rejoin and is kept in the session file (SessionFile, layout 63).
// Pure, so it is tested on its own and with the server (tests/FrameUseBookTests.cpp).
namespace FrameUseBook
{
	// Frames remembered. The base game and its add-ons place a few hundred; past this the one used longest ago is forgotten.
	inline constexpr std::size_t MAX = 1024;

	struct Record
	{
		std::uint32_t frame = 0;     // the placed reference
		std::uint32_t base = 0;      // its furniture: another base under the same id is another frame (a plugin changed)
		std::uint64_t identity = 0;  // the hello identity of who used it last
		std::uint64_t usedAt = 0;    // UTC seconds; 0: not known

		bool operator==(const Record&) const = default;
	};

	// Where a frame stands, as the game that left it there has it.
	struct Place
	{
		std::uint32_t cell = 0;
		std::uint32_t worldspace = 0;
		float         x = 0.0f, y = 0.0f, z = 0.0f;
		float         heading = 0.0f;

		[[nodiscard]] bool IsFinite() const { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && std::isfinite(heading); }

		bool operator==(const Place&) const = default;
	};

	// A frame the host's game saw an NPC get out of (a raider walked off in it), which no player ever used: nobody's suit, and
	// every other game's own untouched one goes there too.
	struct Left
	{
		std::uint32_t frame = 0;
		std::uint32_t base = 0;
		Place         at;

		bool operator==(const Left&) const = default;
	};

	// One frame a player's game tells of.
	struct Use
	{
		std::uint32_t frame = 0;
		std::uint32_t base = 0;
		bool          live = false;  // done just now; else what their save remembers, told once after a join or a load
		std::uint64_t usedAt = 0;    // a remembered one's time, UTC seconds, by the player's own clock; 0: not known
	};

	// Who runs the frame as the use arrives.
	enum class Runner : std::uint8_t
	{
		kNobody,
		kThem,   // the one who tells
		kHost,   // the host's game, which offers to run whatever it has loaded: that alone says nothing of whose suit it is
		kOther,  // another player's
	};

	class Book
	{
	public:
		// Whether the frame goes to the one who tells. Theirs is noted when it does. A live use is noted always: whether it also
		// takes the frame over at once is the claim rules' to say (a short wait after it changed hands), and is not asked here.
		[[nodiscard]] bool Told(const Use& a_use, std::uint64_t a_identity, Runner a_runner, std::uint64_t a_now)
		{
			if (a_use.frame == 0 || a_use.base == 0) {
				return false;
			}
			if (a_use.live) {
				Note({ a_use.frame, a_use.base, a_identity, a_now });
				return true;
			}
			const auto known = Of(a_use.frame, a_use.base);
			const auto usedAt = (std::min)(a_use.usedAt, a_now);  // a clock that runs ahead wins nothing
			if (!known) {
				if (a_runner == Runner::kOther) {
					return false;
				}
			} else if (known->identity != a_identity && usedAt <= known->usedAt) {
				return false;  // the session's word, a tie and an unknown time too
			}
			const bool same = known && known->identity == a_identity;
			Note({ a_use.frame, a_use.base, a_identity, same ? (std::max)(known->usedAt, usedAt) : usedAt });
			return true;
		}

		[[nodiscard]] std::optional<Record> Of(std::uint32_t a_frame, std::uint32_t a_base) const
		{
			const auto it = records.find(a_frame);
			return it != records.end() && it->second.base == a_base ? std::optional{ it->second } : std::nullopt;
		}

		// Whether this player is the last one known to have used the frame, whatever its base: who may lend it.
		[[nodiscard]] bool LastWas(std::uint32_t a_frame, std::uint64_t a_identity) const
		{
			const auto it = records.find(a_frame);
			return a_identity != 0 && it != records.end() && it->second.identity == a_identity;
		}

		// An NPC left the frame there (the host's game's word). False when a player ever used it, or the word is no news.
		[[nodiscard]] bool LeftByNpc(const Left& a_left)
		{
			if (a_left.frame == 0 || a_left.base == 0 || !a_left.at.IsFinite() || used.contains(a_left.frame) || records.contains(a_left.frame)) {
				return false;
			}
			const auto it = left.find(a_left.frame);
			if (it != left.end() ? it->second == a_left : left.size() >= MAX) {
				return false;
			}
			left[a_left.frame] = a_left;
			return true;
		}

		// A player used the frame, or their save says they did, whoever has it now: no NPC's word counts for it any more. True
		// when there was one, which is over.
		[[nodiscard]] bool Taken(std::uint32_t a_frame)
		{
			if (used.size() < 4 * MAX) {
				used.insert(a_frame);
			}
			return left.erase(a_frame) != 0;
		}

		[[nodiscard]] std::vector<Left> AllLeft() const
		{
			std::vector<Left> all;
			all.reserve(left.size());
			for (const auto& [id, one] : left) {
				all.push_back(one);
			}
			std::ranges::sort(all, {}, &Left::frame);
			return all;
		}

		// For the session file: by frame, so the same book is always written the same.
		[[nodiscard]] std::vector<Record> All() const
		{
			std::vector<Record> all;
			all.reserve(records.size());
			for (const auto& [id, record] : records) {
				all.push_back(record);
			}
			std::ranges::sort(all, {}, &Record::frame);
			return all;
		}

		void Restore(const std::vector<Record>& a_records, const std::vector<Left>& a_left = {})
		{
			Clear();
			for (const auto& record : a_records) {
				Note(record);
			}
			for (const auto& one : a_left) {
				(void)LeftByNpc(one);
			}
		}

		void Clear()
		{
			records.clear();
			left.clear();
			used.clear();
		}

		[[nodiscard]] std::size_t Size() const { return records.size(); }

	private:
		void Note(const Record& a_record)
		{
			// A player with no identity can't be known again: whoever was in the book before is not the last one either.
			if (a_record.identity == 0) {
				records.erase(a_record.frame);
				return;
			}
			if (a_record.frame == 0 || a_record.base == 0) {
				return;
			}
			if (!records.contains(a_record.frame) && records.size() >= MAX) {
				records.erase(std::ranges::min_element(records, [](const auto& a_left, const auto& a_right) {
					return a_left.second.usedAt != a_right.second.usedAt ? a_left.second.usedAt < a_right.second.usedAt : a_left.first < a_right.first;
				}));
			}
			records[a_record.frame] = a_record;
		}

		std::unordered_map<std::uint32_t, Record> records;
		std::unordered_map<std::uint32_t, Left>   left;  // never one of records'
		std::unordered_set<std::uint32_t>         used;  // by a player this session, also one the records forgot or could not name
	};
}
