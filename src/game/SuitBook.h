#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

// Which power armor frames are our player's own, and whose pieces a frame of our world shows.
// The engine keeps one frame of the player's, the last they used (PlayerCharacter::lastUsedPowerArmor), and marks no other.
// Getting out gives a frame an owner only where it has none and its cell has one (+98B580, ID 2219448). So a player with
// several suits had one of them known as theirs after each join, and friends saw the others late, never, or bare. This
// book holds every frame our player got into or put a piece on, session or not, and goes with the save.
// A frame a plugin placed is the same reference in every game, and each game keeps its own pieces on it (LootScope). The
// game that runs it tells what it holds as it does for a frame it made (FrameKit.h), and the others only draw that on
// theirs: no item is given or taken, and their own pieces show again as the frame is theirs to use, and before a save.
// Kept free of the game so the rules can be tested. ParkedSuits.cpp does what they say.
namespace SuitBook
{
	constexpr std::size_t   MAX = 256;  // suits written down; the oldest goes for a new one
	constexpr std::uint16_t RECORD_VERSION = 1;

	struct Suit
	{
		std::uint32_t id = 0;
		std::uint32_t base = 0;  // the frame's base: an id made at runtime may be another frame's once the first is gone

		bool operator==(const Suit&) const = default;
	};

	class Book
	{
	public:
		// True when it was not in the book.
		bool Note(const Suit& a_suit)
		{
			if (a_suit.id == 0 || a_suit.base == 0 || Has(a_suit)) {
				return false;
			}
			std::erase_if(suits, [&](const Suit& a_one) { return a_one.id == a_suit.id; });
			times.erase(a_suit.id);  // the frame that had the id before
			if (suits.size() >= MAX) {
				times.erase(suits.front().id);
				suits.erase(suits.begin());
			}
			suits.push_back(a_suit);
			return true;
		}

		[[nodiscard]] bool                     Has(const Suit& a_suit) const { return std::ranges::find(suits, a_suit) != suits.end(); }
		[[nodiscard]] const std::vector<Suit>& All() const { return suits; }
		void                                   Clear()
		{
			suits.clear();
			times.clear();
		}

		// When our player used one of them last (got in or out, or put a piece on), UTC seconds. Two players' saves can hold the
		// same placed frame, and the later use has it for the session (common/FrameUseBook.h).
		void Use(std::uint32_t a_id, std::uint64_t a_at)
		{
			if (std::ranges::find(suits, a_id, &Suit::id) != suits.end() && a_at > UsedAt(a_id)) {
				times[a_id] = a_at;
			}
		}

		// 0: not known (used before the times were kept).
		[[nodiscard]] std::uint64_t UsedAt(std::uint32_t a_id) const
		{
			const auto it = times.find(a_id);
			return it != times.end() ? it->second : 0;
		}

	private:
		std::vector<Suit>                                suits;  // oldest first
		std::unordered_map<std::uint32_t, std::uint64_t> times;
	};

	// The save's record: the version, how many, then each one's id and base. Nothing for an empty book.
	inline std::vector<std::uint8_t> Encode(const std::vector<Suit>& a_suits)
	{
		std::vector<std::uint8_t> out;
		if (a_suits.empty()) {
			return out;
		}
		const auto put = [&](const auto& a_value) {
			const auto* bytes = reinterpret_cast<const std::uint8_t*>(&a_value);
			out.insert(out.end(), bytes, bytes + sizeof(a_value));
		};
		const auto count = static_cast<std::uint16_t>((std::min)(a_suits.size(), MAX));
		put(RECORD_VERSION);
		put(count);
		for (std::size_t i = a_suits.size() - count; i < a_suits.size(); ++i) {
			put(a_suits[i].id);
			put(a_suits[i].base);
		}
		return out;
	}

	constexpr std::size_t MAX_RECORD = 4 + MAX * 8;

	inline std::optional<std::vector<Suit>> Decode(std::span<const std::uint8_t> a_bytes)
	{
		std::uint16_t version = 0;
		std::uint16_t count = 0;
		if (a_bytes.size() < 4) {
			return std::nullopt;
		}
		std::memcpy(&version, a_bytes.data(), 2);
		std::memcpy(&count, a_bytes.data() + 2, 2);
		if (version != RECORD_VERSION || count > MAX || a_bytes.size() != 4 + std::size_t{ count } * 8) {
			return std::nullopt;
		}
		std::vector<Suit> suits(count);
		for (std::size_t i = 0; i < count; ++i) {
			std::memcpy(&suits[i].id, a_bytes.data() + 4 + i * 8, 4);
			std::memcpy(&suits[i].base, a_bytes.data() + 8 + i * 8, 4);
		}
		return suits;
	}

	// When each was used, in a record of its own: a build from before it reads the suits as it always did, and drops this one.
	constexpr std::uint16_t TIMES_VERSION = 1;

	struct Time
	{
		std::uint32_t id = 0;
		std::uint64_t at = 0;

		bool operator==(const Time&) const = default;
	};

	inline std::vector<Time> TimesOf(const Book& a_book)
	{
		std::vector<Time> out;
		for (const auto& suit : a_book.All()) {
			if (const auto at = a_book.UsedAt(suit.id)) {
				out.push_back({ suit.id, at });
			}
		}
		return out;
	}

	inline std::vector<std::uint8_t> EncodeTimes(const std::vector<Time>& a_times)
	{
		std::vector<std::uint8_t> out;
		if (a_times.empty()) {
			return out;
		}
		const auto put = [&](const auto& a_value) {
			const auto* bytes = reinterpret_cast<const std::uint8_t*>(&a_value);
			out.insert(out.end(), bytes, bytes + sizeof(a_value));
		};
		const auto count = static_cast<std::uint16_t>((std::min)(a_times.size(), MAX));
		put(TIMES_VERSION);
		put(count);
		for (std::size_t i = 0; i < count; ++i) {
			put(a_times[i].id);
			put(a_times[i].at);
		}
		return out;
	}

	constexpr std::size_t MAX_TIMES_RECORD = 4 + MAX * 12;

	inline std::optional<std::vector<Time>> DecodeTimes(std::span<const std::uint8_t> a_bytes)
	{
		std::uint16_t version = 0;
		std::uint16_t count = 0;
		if (a_bytes.size() < 4) {
			return std::nullopt;
		}
		std::memcpy(&version, a_bytes.data(), 2);
		std::memcpy(&count, a_bytes.data() + 2, 2);
		if (version != TIMES_VERSION || count > MAX || a_bytes.size() != 4 + std::size_t{ count } * 12) {
			return std::nullopt;
		}
		std::vector<Time> times(count);
		for (std::size_t i = 0; i < count; ++i) {
			std::memcpy(&times[i].id, a_bytes.data() + 4 + i * 12, 4);
			std::memcpy(&times[i].at, a_bytes.data() + 8 + i * 12, 8);
		}
		return times;
	}

	// ---- One parked before the book was kept -------------------------------------------------------------------------

	struct Standing
	{
		bool copy = false;           // the session's, or one an older version left (FrameShare::Copy, its mark)
		bool holdsItems = false;     // copies up to 0.32 stood empty, and may have reached a save
		bool ownSettlement = false;  // in the build area of a settlement our player owns
	};

	// A suit with pieces on it in our player's own settlement was parked there by them: no encounter leaves one there.
	constexpr bool MineByPlace(const Standing& a_frame)
	{
		return !a_frame.copy && a_frame.holdsItems && a_frame.ownSettlement;
	}

	// Another game's word of where a frame stands can come before its word that the frame is its player's own suit (sent within
	// 2 s of their game running it: twice FrameKit::READ_INTERVAL and the second a suit's pieces take to be back on it). Ours
	// is moved for theirs only once that word has had the time to come.
	constexpr auto SUIT_WORD_WAIT = std::chrono::seconds(5);

	template <class Duration>
	constexpr bool MayStillBeSuit(Duration a_since)
	{
		return a_since < SUIT_WORD_WAIT;
	}
}
