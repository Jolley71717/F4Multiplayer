#pragma once

#include "Protocol.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <numbers>
#include <optional>
#include <vector>

// The piece somebody holds in workshop mode (a new piece's ghost, or one they grabbed), shown to the others as a see-through
// copy that moves as it does (Protocol::Placing). What our game says of ours (Sender), and what it shows of theirs (Shown).
// No game code, so it can be tested (tests/PlacingTests.cpp).
namespace PlacingRules
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	inline constexpr auto  SETTLE = 300ms;    // the same object held this long is said: scrolling the build menu makes a ghost for every row
	inline constexpr auto  GAP = 100ms;       // between two words of one piece
	inline constexpr auto  STILL = 2s;        // one that stays as it is, said again: for whoever joined, or missed the last word
	inline constexpr float MOVED = 1.0f;      // units
	inline constexpr float TURNED = 0.01f;    // radians, about half a degree
	inline constexpr auto  SILENCE = 5s;      // no word in this long: gone (two of STILL may be lost)
	inline constexpr auto  GLIDE = 150ms;     // from where it is shown to where the newest word has it
	inline constexpr float JUMP = 1000.0f;    // farther than this it is put there, not moved
	inline constexpr float SEEN_FROM = 8000.0f;  // units from our player
	inline constexpr float FADE = 0.5f;
	inline constexpr float FADE_BLOCKED = 0.25f;  // where it can't be put down

	// What workshop mode holds now.
	struct Held
	{
		std::uint32_t        base = 0;
		std::uint32_t        cell = 0;  // an interior's, or 0 outside
		std::uint32_t        worldspace = 0;
		std::array<float, 3> position{};
		std::array<float, 3> rotation{};
		float                scale = 1.0f;
		bool                 canPlace = false;
	};

	struct Word
	{
		Protocol::Placing said;
		bool              reliable = false;  // the first of a piece and its end; between them a later one makes up for a lost one
	};

	// The shorter way round from one angle to another.
	[[nodiscard]] inline float Turn(float a_from, float a_to)
	{
		return std::remainder(a_to - a_from, 2.0f * std::numbers::pi_v<float>);
	}

	[[nodiscard]] inline float Apart(const std::array<float, 3>& a_one, const std::array<float, 3>& a_other)
	{
		return std::hypot(a_one[0] - a_other[0], a_one[1] - a_other[1], a_one[2] - a_other[2]);
	}

	// A turn as the engine keeps one (rows of a rotation), and as three angles for the wire: X, then Y, then Z. A held piece's
	// angles are read off what is drawn (its reference's own are set only once it is put down) and made back into a turn in the
	// other game, both here, so the two always agree.
	using Matrix = std::array<std::array<float, 3>, 3>;

	[[nodiscard]] inline Matrix MatrixOf(const std::array<float, 3>& a_angles)
	{
		const auto [sx, sy, sz] = std::array{ std::sin(a_angles[0]), std::sin(a_angles[1]), std::sin(a_angles[2]) };
		const auto [cx, cy, cz] = std::array{ std::cos(a_angles[0]), std::cos(a_angles[1]), std::cos(a_angles[2]) };
		return { { { cy * cz, cy * sz, -sy },
			{ sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy },
			{ cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy } } };
	}

	[[nodiscard]] inline std::array<float, 3> AnglesOf(const Matrix& a_turn)
	{
		const auto y = std::asin(std::clamp(-a_turn[0][2], -1.0f, 1.0f));
		if (std::hypot(a_turn[0][0], a_turn[0][1]) < 1e-4f) {
			return { std::atan2(-a_turn[2][1], a_turn[1][1]), y, 0.0f };  // stood on end: X and Z turn it alike, so X has it all
		}
		return { std::atan2(a_turn[1][2], a_turn[2][2]), y, std::atan2(a_turn[0][1], a_turn[0][0]) };
	}

	// What our game tells the others of the piece our player holds.
	class Sender
	{
	public:
		// a_held: nothing held, or nothing to show (a wire, an object with no model or made at runtime).
		[[nodiscard]] std::optional<Word> Frame(const std::optional<Held>& a_held, Clock::time_point a_now)
		{
			const auto next = a_held ? Of(*a_held) : Protocol::Placing{};
			if (next.base != candidate) {
				candidate = next.base;
				since = a_now;
			}
			if (said && said->base != next.base) {
				said.reset();
				return Word{ { .sequence = ++sequence }, true };
			}
			if (next.base == 0 || !Protocol::IsSanePlacing(next)) {
				return std::nullopt;
			}
			if (!said) {
				return a_now - since >= SETTLE ? std::optional{ Say(next, true, a_now) } : std::nullopt;
			}
			const auto quiet = a_now - saidAt;
			return quiet >= STILL || (quiet >= GAP && Differs(*said, next)) ? std::optional{ Say(next, false, a_now) } : std::nullopt;
		}

		// Another session, or none: nobody there was told of anything. The numbers go on.
		void Forget()
		{
			said.reset();
			candidate = 0;
		}

	private:
		static Protocol::Placing Of(const Held& a_held)
		{
			return { .base = a_held.base, .cell = a_held.cell, .worldspace = a_held.worldspace, .position = a_held.position, .rotation = a_held.rotation, .scale = a_held.scale, .canPlace = a_held.canPlace };
		}

		static bool Differs(const Protocol::Placing& a_said, const Protocol::Placing& a_now)
		{
			return a_said.cell != a_now.cell || a_said.worldspace != a_now.worldspace || a_said.canPlace != a_now.canPlace || a_said.scale != a_now.scale ||
			       Apart(a_said.position, a_now.position) >= MOVED ||
			       std::ranges::any_of(std::array{ 0, 1, 2 }, [&](int a_axis) { return std::abs(Turn(a_said.rotation[a_axis], a_now.rotation[a_axis])) >= TURNED; });
		}

		Word Say(Protocol::Placing a_word, bool a_reliable, Clock::time_point a_now)
		{
			a_word.sequence = ++sequence;
			said = a_word;
			saidAt = a_now;
			return { a_word, a_reliable };
		}

		std::uint32_t                    candidate = 0;  // the object held now
		Clock::time_point                since{};        // ...since then
		std::optional<Protocol::Placing> said;           // the last word of the piece the others are shown
		Clock::time_point                saidAt{};
		std::uint32_t                    sequence = 0;
	};

	struct Pose
	{
		std::array<float, 3> position{};
		std::array<float, 3> rotation{};
	};

	// One player's piece, as it is to be shown now.
	struct View
	{
		std::uint32_t playerId = 0;
		std::uint32_t base = 0;
		std::uint32_t cell = 0;
		std::uint32_t worldspace = 0;
		Pose          pose;
		float         scale = 1.0f;
		float         fade = FADE;
	};

	// Where our player is.
	struct Viewer
	{
		std::uint32_t        cell = 0;  // an interior's, or 0 outside
		std::uint32_t        worldspace = 0;
		std::array<float, 3> position{};
	};

	[[nodiscard]] inline bool InSight(const View& a_view, const Viewer& a_viewer)
	{
		const bool sameSpace = a_viewer.cell != 0 ? a_view.cell == a_viewer.cell : a_view.cell == 0 && a_viewer.worldspace != 0 && a_view.worldspace == a_viewer.worldspace;
		return sameSpace && Apart(a_view.pose.position, a_viewer.position) <= SEEN_FROM;
	}

	// The others' pieces: one a player.
	class Shown
	{
	public:
		// False: an old word, passed by a newer one. After SILENCE any number is taken: their game may have started again.
		bool Hear(const Protocol::Placing& a_word, Clock::time_point a_now)
		{
			const auto [it, fresh] = pieces.try_emplace(a_word.playerId);
			auto& piece = it->second;
			if (!fresh && a_now - piece.heardAt < SILENCE && !Protocol::IsNewerSequence(a_word.sequence, piece.word.sequence)) {
				return false;
			}
			const bool same = !fresh && Stands(piece, a_now) && piece.word.base == a_word.base && piece.word.cell == a_word.cell && piece.word.worldspace == a_word.worldspace;
			const auto at = same ? At(piece, a_now) : Pose{};
			const Pose to{ a_word.position, a_word.rotation };
			piece.from = same && Apart(at.position, to.position) <= JUMP ? at : to;
			piece.word = a_word;
			piece.heardAt = a_now;
			return true;
		}

		[[nodiscard]] std::vector<View> Now(Clock::time_point a_now) const
		{
			std::vector<View> out;
			for (const auto& [player, piece] : pieces) {
				if (Stands(piece, a_now)) {
					out.push_back({ player, piece.word.base, piece.word.cell, piece.word.worldspace, At(piece, a_now), piece.word.scale, piece.word.canPlace ? FADE : FADE_BLOCKED });
				}
			}
			return out;
		}

		void Left(std::uint32_t a_player) { pieces.erase(a_player); }
		void Clear() { pieces.clear(); }

	private:
		struct Piece
		{
			Protocol::Placing word;  // base 0: ended, kept for its number
			Pose              from;  // where it was shown as the word came
			Clock::time_point heardAt{};
		};

		static bool Stands(const Piece& a_piece, Clock::time_point a_now) { return a_piece.word.base != 0 && a_now - a_piece.heardAt < SILENCE; }

		static Pose At(const Piece& a_piece, Clock::time_point a_now)
		{
			const auto done = std::clamp(std::chrono::duration<float>(a_now - a_piece.heardAt) / std::chrono::duration<float>(GLIDE), 0.0f, 1.0f);
			if (done >= 1.0f) {
				return { a_piece.word.position, a_piece.word.rotation };
			}
			auto pose = a_piece.from;
			for (std::size_t i = 0; i < 3; ++i) {
				pose.position[i] += (a_piece.word.position[i] - pose.position[i]) * done;
				pose.rotation[i] += Turn(pose.rotation[i], a_piece.word.rotation[i]) * done;
			}
			return pose;
		}

		std::map<std::uint32_t, Piece> pieces;
	};
}
