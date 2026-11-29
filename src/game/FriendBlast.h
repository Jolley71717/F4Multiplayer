#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// A friend's explosion is set off in our game too (WeaponFire::ApplyExplosion): it is the only thing that hurts the
// enemies our game runs there, as their game's copy hurts theirs. Until 0.25.0 it hurt whoever stood beside it here, our
// player and our companion with friendly fire off too (GitHub #675): a friend's grenade at our feet, the fire their
// Molotov left, the cold of their cryo grenade, the radiation of their nuka grenade.
//
// So what our game sets off for a friend is written down, and what it leaves with it (game/FriendBlasts.cpp reads
// the engine):
// - the explosion itself, the one ApplyExplosion placed for their report (Explosion, a reference of this run);
// - what that explosion placed as it began (its record's placed object, Explosion::createdRef): a Molotov's fire, a
//   nuka grenade's second blast and the radiation that one leaves, a cryo grenade's piece, and so on down the line;
// - a piece of it (a chain explosion's next blast: the same record, nobody's, within its reach as it starts);
// - a fire its impact left (a mini nuke's flames: the impact data's hazard, which names no explosion), told by where
//   and when it started: nobody's, made at runtime, young, beside one of the friend's blasts of the last seconds.
// With friendly fire off (the host's bFriendlyFire) none of these reaches our player or our companions: the engine is
// told the explosion has dealt its blow on them already (each target's own "processed" bit), and a hazard skips them as
// it applies its spell, so no damage, no burn or freeze, no knock-down. Everyone else here takes it as before: the
// enemies, the copies (BlastShield and CopyWatch, as before), the settlers. With friendly fire on it hurts our player
// once, here: their game never passes its own blast's blows on our stand-in (RemoteEdits::DealtThere, CopyHealth::
// PassedToStandIn), and its fire never reaches our stand-in there (a hazard an actor owns hurts only those hostile to
// it). It is counted and logged as the friend's.
//
// An NPC's explosion, a trap's, a destructible object's (a car a friend shot) and a death blast are no friend's: they
// hurt everyone, as before. Kept free of the game so it can be tested.
namespace FriendBlast
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	// Who a blast reaches here, as the rule sees them.
	enum class Target : std::uint8_t
	{
		kOurPlayer,
		kOurCompanion,  // an NPC in CurrentCompanionFaction in our game (our companion, Dogmeat)
		kAnyoneElse,    // the enemies, copies of friends' NPCs, settlers, a friend's stand-in
	};

	// Whether a blast set off for a_friend (the player whose game reported it; 0: no friend's, an NPC's, a trap's) is kept
	// from a_target: our player and our companions, with friendly fire off.
	constexpr bool Spares(std::uint32_t a_friend, bool a_friendlyFire, Target a_target)
	{
		return a_friend != 0 && !a_friendlyFire && a_target != Target::kAnyoneElse;
	}

	// Whether a friend's blast reaching a_target here is a hit of theirs on us that counts (friendly fire on): counted and
	// logged as theirs.
	constexpr bool Credited(std::uint32_t a_friend, bool a_friendlyFire, Target a_target)
	{
		return a_friend != 0 && a_friendlyFire && a_target != Target::kAnyoneElse;
	}

	// What a friend's explosion left begins within this of it, on the world's clock (game/GameClock.h): its placed object
	// and a chain's next piece in its first frames, its impact's fires as it lands.
	inline constexpr auto FRESH = 2s;
	// An explosion is asked about while it may still place something or deal a blow (its own life is a few seconds).
	inline constexpr auto EXPLOSION_KEPT = 10s;
	// A hazard burns on for its record's lifetime (a Molotov's 8 s, a nuka grenade's radiation 30 s): kept this long.
	inline constexpr auto HAZARD_KEPT = 120s;
	// A hazard is young this many of its own seconds (Hazard::age): one first seen older was never a friend's leftover.
	inline constexpr float YOUNG = 3.0f;
	// Beyond the explosion's own radius, where its leftovers may start (a Molotov's fire drops to the ground).
	inline constexpr float MARGIN = 256.0f;
	inline constexpr std::size_t MAX = 256;  // a guard: a friend's explosive minigun fires a few a second

	// A form id our game made at runtime (a placed explosion or hazard), not a plugin's reference.
	constexpr bool Runtime(std::uint32_t a_formId)
	{
		return (a_formId >> 24) == 0xFF;
	}

	// Whether a hazard our game has not written down can be a friend's leftover at all: nobody owns it (an NPC's or our
	// player's Molotov names its thrower), our game made it, and it is young (a_age, its own seconds).
	constexpr bool MayBeLeftover(bool a_owned, std::uint32_t a_formId, float a_age)
	{
		return !a_owned && Runtime(a_formId) && a_age >= 0.0f && a_age <= YOUNG;
	}

	// Whether an explosion our game has not written down can be a piece of a friend's: nobody set it off.
	constexpr bool MayBePiece(bool a_owned, std::uint32_t a_formId)
	{
		return !a_owned && Runtime(a_formId);
	}

	enum class Kind : std::uint8_t
	{
		kExplosion,
		kHazard,
	};

	// A thing our game set off or keeps for a friend, or one it set off for nobody's (player 0: an NPC's explosion a
	// friend's game reported, a destructible's stage, a trap's), so that what that one leaves, or a piece of it, is never
	// taken for a friend's blast beside it (a raider's Molotov thrown back at a friend's grenade). Its handle is the
	// engine's (a reference's handle has a use count in it, so one freed and made again is another handle), its base the
	// record it was made from.
	struct Entry
	{
		std::uint32_t     handle = 0;
		std::uint32_t     base = 0;
		std::uint32_t     player = 0;  // whose (0: set off here for nobody's)
		Kind              kind = Kind::kExplosion;
		Clock::time_point at{};  // written down (the world's time)
		std::uint32_t     space = 0;  // the interior cell's or the worldspace's form id
		float             x = 0.0f;
		float             y = 0.0f;
		float             z = 0.0f;
		float             reach = 0.0f;  // an explosion's: its radius and MARGIN
	};

	class Book
	{
	public:
		// A thing written down again (the same handle) is replaced.
		void Add(const Entry& a_entry)
		{
			if (a_entry.handle == 0) {
				return;
			}
			std::erase_if(entries, [&](const Entry& a_old) { return a_old.handle == a_entry.handle; });
			if (entries.size() >= MAX) {
				entries.erase(entries.begin());  // the oldest
			}
			entries.push_back(a_entry);
		}

		// Whose a_handle (made from a_base) is: a friend's player, 0 for one set off here for nobody's, none when it isn't
		// written down.
		[[nodiscard]] std::optional<std::uint32_t> Of(std::uint32_t a_handle, std::uint32_t a_base, Clock::time_point a_now) const
		{
			if (a_handle == 0) {
				return std::nullopt;
			}
			for (const auto& entry : entries) {
				if (entry.handle == a_handle && entry.base == a_base && Kept(entry, a_now)) {
					return entry.player;
				}
			}
			return std::nullopt;
		}

		// An explosion written down within a_within before a_now whose reach covers the spot, in the same space; with
		// a_base (not 0), only one made from it (a chain's next piece). Its player, 0 for none. Only a spot no explosion of
		// nobody's covers is a friend's (the newest friend's there): beside a friend's blast and our own, an NPC's or a
		// trap's too, what is left there is nobody's and hurts as it always did (our own fire burns us, an NPC's Molotov too).
		[[nodiscard]] std::uint32_t Near(std::uint32_t a_base, std::uint32_t a_space, float a_x, float a_y, float a_z, Clock::time_point a_now,
			Clock::duration a_within = FRESH) const
		{
			std::uint32_t found = 0;
			for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
				const auto& entry = *it;
				if (entry.kind != Kind::kExplosion || entry.space != a_space || (a_base != 0 && entry.base != a_base)) {
					continue;
				}
				if (entry.at > a_now || a_now - entry.at > a_within) {
					continue;
				}
				const float dx = a_x - entry.x;
				const float dy = a_y - entry.y;
				const float dz = a_z - entry.z;
				const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
				if (!std::isfinite(distance) || distance > entry.reach) {
					continue;
				}
				if (entry.player == 0) {
					return 0;
				}
				if (found == 0) {
					found = entry.player;
				}
			}
			return found;
		}

		// The explosions still worth asking what they placed (written down within EXPLOSION_KEPT), nobody's too.
		[[nodiscard]] std::vector<Entry> Explosions(Clock::time_point a_now) const
		{
			std::vector<Entry> out;
			for (const auto& entry : entries) {
				if (entry.kind == Kind::kExplosion && Kept(entry, a_now)) {
					out.push_back(entry);
				}
			}
			return out;
		}

		void Prune(Clock::time_point a_now)
		{
			std::erase_if(entries, [&](const Entry& a_entry) { return !Kept(a_entry, a_now); });
		}

		void Clear() { entries.clear(); }

		[[nodiscard]] bool        Empty() const { return entries.empty(); }
		[[nodiscard]] std::size_t Size() const { return entries.size(); }

	private:
		static bool Kept(const Entry& a_entry, Clock::time_point a_now)
		{
			const auto keep = a_entry.kind == Kind::kExplosion ? Clock::duration{ EXPLOSION_KEPT } : Clock::duration{ HAZARD_KEPT };
			return a_entry.at <= a_now && a_now - a_entry.at <= keep;
		}

		std::vector<Entry> entries;
	};
}
