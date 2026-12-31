#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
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
			if (suits.size() >= MAX) {
				suits.erase(suits.begin());
			}
			suits.push_back(a_suit);
			return true;
		}

		[[nodiscard]] bool                     Has(const Suit& a_suit) const { return std::ranges::find(suits, a_suit) != suits.end(); }
		[[nodiscard]] const std::vector<Suit>& All() const { return suits; }
		void                                   Clear() { suits.clear(); }

	private:
		std::vector<Suit> suits;  // oldest first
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

	// ---- Whose pieces a frame of our world shows ---------------------------------------------------------------------

	struct LookFacts
	{
		bool heard = false;   // a friend's game told what it holds
		bool theirs = false;  // that friend's game runs it now
		bool here = false;    // it stands here with its 3D in
		bool inUse = false;   // someone here is in it or getting in, or it is switched off
		bool shown = false;   // their latest pieces are drawn on this very 3D
		bool drawn = false;   // we drew a friend's pieces on this very 3D, and ours are not back
	};

	enum class Look
	{
		kLeave,
		kTheirs,  // draw the friend's
		kOurs,    // draw what it holds here again
	};

	constexpr Look ChooseLook(const LookFacts& a_facts)
	{
		if (!a_facts.here) {
			return Look::kLeave;  // its next 3D is made with what it holds here
		}
		if (a_facts.heard && a_facts.theirs && !a_facts.inUse) {
			return a_facts.shown ? Look::kLeave : Look::kTheirs;
		}
		return a_facts.drawn ? Look::kOurs : Look::kLeave;
	}
}
