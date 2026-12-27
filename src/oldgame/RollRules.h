#pragma once

#include "Protocol.h"
#include "game/HookChain.h"
#include "game/SharedRoll.h"
#include "oldgame/OldGameRules.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// The same enemy at a leveled spot on old Fallout 4: what is decided, with no game needed, so it is unit tested against the real
// server (tests/OldGameRollTests.cpp). The game side is oldgame/Rolls.cpp.
//
// The roll is the current game's own (game/SharedRoll.h, docs/SHARED-ROLLS.md), and so are the messages and the server. Each game
// picks from the session's number, its enemies' level, the reference and how often that one died, so all of them pick the same
// without asking. An enemy the session has a roll of already, told by the game that ran it first, is made that one.
//
// Left out: enemies made as the game runs, and any change to one that was rolled before (a save's, or one met before joining).
namespace RollRules
{
	using SharedRoll::Templates;

	// Whether the session has a say in what a reference is rolled as.
	[[nodiscard]] constexpr bool Shared(std::uint32_t a_ref)
	{
		return Protocol::IsShareableRef(a_ref) && !SharedRoll::RolledByGlobals(a_ref);
	}

	// What the session says that a pick is made of.
	struct Terms
	{
		std::uint64_t session = 0;
		std::uint16_t level = 0;
		std::uint16_t legendaryMult = 0;  // thousandths, 0 for our own difficulty's
		std::uint16_t life = 0;           // how often it died in the session
	};

	// What the game says of the reference.
	struct Place
	{
		std::uint32_t                   ref = 0;
		std::uint32_t                   base = 0;  // the NPC it was placed as
		std::optional<SharedRoll::Zone> zone;
		float                           modifier = 1.0f;  // an easy or a boss placement
		std::int32_t                    allBelow = 0;
		float                           legendaryMult = 1.0f;  // our difficulty's
		bool                            mayBeLegendary = true;
	};

	struct PickArgs
	{
		SharedRoll::Levels levels;
		std::uint64_t      seed = 0;
		float              legendaryMult = 1.0f;
	};

	// A session of old games has one load order (OldGameRules::SessionHash), so a reference has the same number in each of them,
	// and is keyed by it as it stands. (The current game keys it by its plugin's name, as its sessions mix load orders.)
	[[nodiscard]] inline PickArgs ArgsFor(const Place& a_place, const Terms& a_terms)
	{
		PickArgs args;
		args.levels.plain = SharedRoll::ListLevel(a_terms.level, a_place.modifier, a_place.zone);
		args.levels.legendary = SharedRoll::ListLevel(a_terms.level, 1.0f, a_place.zone);
		args.levels.allBelow = a_place.allBelow < 0 ? SharedRoll::AllBelow::kNever : a_place.allBelow == 1 ? SharedRoll::AllBelow::kAlways : SharedRoll::AllBelow::kDefault;
		args.levels.legendaryAllowed = a_place.mayBeLegendary;
		args.seed = SharedRoll::SeedOf(a_terms.session, SharedRoll::StableKey(OldGameRules::GAME_NAME, a_place.ref), a_terms.life);
		args.legendaryMult = a_terms.legendaryMult != 0 ? static_cast<float>(a_terms.legendaryMult) / 1000.0f : a_place.legendaryMult;
		return args;
	}

	// What an enemy is to be built as.
	struct Roll
	{
		std::uint32_t ref = 0;
		std::uint32_t base = 0;
		Templates     templates{};
		std::uint16_t mask = 0;
		std::uint16_t level = 0;         // a told roll's own level
		std::uint16_t sessionLevel = 0;  // a pick's, which its level is made from
		bool          told = false;      // another game's or our own report, else a pick
		bool          legendary = false;
	};

	[[nodiscard]] inline Roll FromPick(const Place& a_place, const Terms& a_terms, const SharedRoll::Picked& a_picked)
	{
		return { .ref = a_place.ref, .base = a_place.base, .templates = a_picked.templates, .mask = a_picked.mask, .sessionLevel = a_terms.level, .legendary = a_picked.legendary };
	}

	// The level for an NPC whose own is its player's times a_mult1000. Each game's player has another, so it gets one of its own. 0 is none.
	[[nodiscard]] inline std::uint16_t LevelFor(const Roll& a_roll, std::uint16_t a_mult1000, std::uint16_t a_min, std::uint16_t a_max)
	{
		return a_roll.level != 0        ? (std::min)(a_roll.level, Protocol::MAX_IDENTITY_LEVEL) :
		       a_roll.sessionLevel != 0 ? SharedRoll::NpcLevel(a_roll.sessionLevel, a_mult1000, a_min, a_max) :
		                                  std::uint16_t{ 0 };
	}

	// One number for a roll's NPCs, for the log. Two players' logs have the same one for the same enemy.
	[[nodiscard]] constexpr std::uint32_t PrintOf(const Templates& a_templates)
	{
		std::uint64_t print = 0;
		for (const auto id : a_templates) {
			print = SharedRoll::Combine(print, id);
		}
		return static_cast<std::uint32_t>(print);
	}

	// What the session says of rolls. The main thread hears the server and reports. The game asks from whatever thread it builds an
	// enemy on. Nothing of the game is read under the lock.
	class Book
	{
	public:
		void Welcomed(std::uint64_t a_session)
		{
			Left();
			const std::scoped_lock l{ lock };
			session = a_session;
		}

		void Left()
		{
			const std::scoped_lock l{ lock };
			session = 0;
			world = {};
			rolls.clear();
			lives.clear();
			told.reset();
		}

		void Hear(std::span<const std::uint8_t> a_data)
		{
			using enum Protocol::MessageType;
			const auto             type = Protocol::PeekType(a_data);
			const std::scoped_lock l{ lock };
			if (!type || session == 0) {
				return;
			}
			switch (*type) {
			case kSessionWorld:
				if (const auto msg = Protocol::DecodeSessionWorld(a_data)) {
					world = *msg;
				}
				break;
			case kRollLives:
				if (const auto list = Protocol::DecodeRollLives(a_data)) {
					for (const auto& one : *list) {
						if (!lives.contains(one.refId) && lives.size() >= Protocol::MAX_SESSION_ROLLS) {
							continue;
						}
						if (std::exchange(lives[one.refId], one.lives) != one.lives) {
							rolls.erase(one.refId);  // that life is over, and the next is rolled anew
						}
					}
				}
				break;
			case kNpcIdentity:
				if (const auto msg = Protocol::DecodeNpcIdentity(a_data)) {
					Keep(*msg);
				}
				break;
			case kNpcIdentities:
				if (const auto list = Protocol::DecodeNpcIdentities(a_data)) {
					for (const auto& one : *list) {
						Keep(one);
					}
				}
				break;
			default:
				break;
			}
		}

		// The roll there is of an enemy placed as a_base.
		[[nodiscard]] std::optional<Roll> Known(std::uint32_t a_ref, std::uint32_t a_base) const
		{
			const std::scoped_lock l{ lock };
			const auto             it = rolls.find(a_ref);
			if (it == rolls.end() || it->second.originalBase != a_base) {
				return std::nullopt;
			}
			const auto& one = it->second;
			return Roll{ .ref = a_ref, .base = a_base, .templates = one.templates, .mask = one.mask, .level = one.level, .told = true, .legendary = (one.flags & Protocol::NpcIdentity::kLegendary) != 0 };
		}

		// What to pick by. None outside a session, before anyone's level is known, and where the host has each game roll its own.
		[[nodiscard]] std::optional<Terms> TermsFor(std::uint32_t a_ref) const
		{
			const std::scoped_lock l{ lock };
			if (session == 0 || world.level == 0 || !Shared(a_ref)) {
				return std::nullopt;
			}
			const auto life = lives.find(a_ref);
			return Terms{ session, world.level, world.legendaryMult, life != lives.end() ? life->second : std::uint16_t{ 0 } };
		}

		// Whether the session is still to be told what a_ref, which our game runs, was rolled as.
		[[nodiscard]] bool Wants(std::uint32_t a_ref) const
		{
			const std::scoped_lock l{ lock };
			return session != 0 && Shared(a_ref) && !rolls.contains(a_ref) && rolls.size() < Protocol::MAX_SESSION_ROLLS;
		}

		// Told once, and kept, so a load of an older save makes the same one again. The server keeps the first game's.
		[[nodiscard]] std::optional<std::vector<std::uint8_t>> Report(const Protocol::NpcIdentity& a_ours)
		{
			if (!Wants(a_ours.refId) || !Whole(a_ours)) {
				return std::nullopt;
			}
			const std::scoped_lock l{ lock };
			rolls[a_ours.refId] = a_ours;
			return Protocol::Encode(a_ours, Protocol::MessageType::kReportNpcIdentity);
		}

		// Our player's level and difficulty, which the server makes the session's from. Told when one changes.
		// a_health: percent, at least 1, because 0 says our player is dead.
		[[nodiscard]] std::optional<std::vector<std::uint8_t>> Status(std::uint16_t a_level, std::int32_t a_difficulty, float a_legendaryMult, float a_health)
		{
			Protocol::PlayerStatus status;
			status.level = (std::min)(a_level, Protocol::MAX_IDENTITY_LEVEL);
			status.difficulty = a_difficulty >= 0 && a_difficulty <= Protocol::MAX_DIFFICULTY ? static_cast<std::uint8_t>(a_difficulty) : Protocol::NO_DIFFICULTY;
			status.legendaryMult = std::isfinite(a_legendaryMult) ? static_cast<std::uint16_t>(std::clamp(std::lround(std::clamp(a_legendaryMult, 0.0f, 10.0f) * 1000.0f), 0L, static_cast<long>(Protocol::MAX_LEGENDARY_MULT))) : std::uint16_t{ 0 };
			const std::scoped_lock l{ lock };
			if (session == 0 || status.level == 0 || told == status) {
				return std::nullopt;
			}
			told = status;
			status.health = std::isfinite(a_health) ? static_cast<std::uint8_t>(std::clamp(a_health, 1.0f, 100.0f)) : std::uint8_t{ 100 };
			return Protocol::Encode(status, Protocol::MessageType::kReportStatus);
		}

		[[nodiscard]] Protocol::SessionWorld World() const
		{
			const std::scoped_lock l{ lock };
			return world;
		}

	private:
		[[nodiscard]] static bool Whole(const Protocol::NpcIdentity& a_one) { return a_one.originalBase != 0 && a_one.mask != 0; }

		// Under the lock.
		void Keep(const Protocol::NpcIdentity& a_one)
		{
			if (Shared(a_one.refId) && Whole(a_one) && (rolls.contains(a_one.refId) || rolls.size() < Protocol::MAX_SESSION_ROLLS)) {
				rolls[a_one.refId] = a_one;
			}
		}

		mutable std::mutex                                       lock;
		std::uint64_t                                            session = 0;
		Protocol::SessionWorld                                   world;
		std::unordered_map<std::uint32_t, Protocol::NpcIdentity> rolls;
		std::unordered_map<std::uint32_t, std::uint16_t>         lives;
		std::optional<Protocol::PlayerStatus>                    told;  // our last status, with no health
	};

	// What was decided at the resolver's first call, until its second one takes it. Both push their return address to the same place on
	// the stack, which is what tells one run of the resolver from another inside it on the same thread. The stack grows down, so
	// what is left at or below a run's place as it begins is from one that ended without its second call.
	// One for each thread, so it needs no constructor at run time.
	template <class T, std::size_t N = 8>
	class Frames
	{
	public:
		// A run begins.
		constexpr void Enter(std::uintptr_t a_frame)
		{
			while (count != 0 && kept[count - 1].frame <= a_frame) {
				--count;
			}
		}

		// ... and this is what it is to build. False: too many inside one another, so the game builds its own.
		constexpr bool Keep(std::uintptr_t a_frame, const T& a_value)
		{
			Enter(a_frame);
			if (count == N) {
				return false;
			}
			kept[count++] = { a_frame, a_value };
			return true;
		}

		// The run's second call.
		constexpr std::optional<T> Take(std::uintptr_t a_frame)
		{
			while (count != 0 && kept[count - 1].frame < a_frame) {
				--count;
			}
			if (count == 0 || kept[count - 1].frame != a_frame) {
				return std::nullopt;
			}
			return kept[--count].value;
		}

	private:
		struct One
		{
			std::uintptr_t frame = 0;
			T              value{};
		};
		std::array<One, N> kept{};
		std::size_t        count = 0;
	};

	// A call in the game's code that is to be patched, and where it leads as it was read. Patched only while it still leads there.
	struct Site
	{
		std::string_view            what;
		std::uintptr_t              at = 0;
		std::array<std::uint8_t, 5> bytes{};
		std::uintptr_t              target = 0;
	};

	[[nodiscard]] constexpr bool AsRead(const Site& a_site)
	{
		return a_site.at != 0 && a_site.target != 0 && HookChain::CallTarget(a_site.bytes, a_site.at) == a_site.target;
	}

	// The game's scale above a zone's lowest level is read out of its own multiplication, F3 0F 59 0D and how far on the number is
	// (mulss xmm1, [rip+disp32]). Where that number is, or none when the code is another.
	[[nodiscard]] constexpr std::optional<std::uintptr_t> ScaleAt(std::span<const std::uint8_t, 8> a_bytes, std::uintptr_t a_at)
	{
		if (a_bytes[0] != 0xF3 || a_bytes[1] != 0x0F || a_bytes[2] != 0x59 || a_bytes[3] != 0x0D) {
			return std::nullopt;
		}
		std::uint32_t raw = 0;
		for (std::size_t i = 0; i < 4; ++i) {
			raw |= static_cast<std::uint32_t>(a_bytes[4 + i]) << (8 * i);
		}
		return a_at + 8 + static_cast<std::uintptr_t>(static_cast<std::intptr_t>(static_cast<std::int32_t>(raw)));
	}
}
