// A friend's explosion set off in our game, and what it leaves, reach our player and our companions only with friendly
// fire on (FriendBlast.h; game/FriendBlasts.cpp asks it as the engine deals the blast's blows and the hazard's ticks).

#include "Test.h"

#include "game/FriendBlast.h"

#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <limits>

namespace
{
	using namespace std::chrono_literals;
	using FriendBlast::Book;
	using FriendBlast::Clock;
	using FriendBlast::Entry;
	using FriendBlast::Kind;
	using FriendBlast::Target;

	constexpr std::uint32_t FRIEND = 2;
	constexpr std::uint32_t OTHER_FRIEND = 3;
	constexpr std::uint32_t COMMONWEALTH = 0x0000003C;
	constexpr std::uint32_t VAULT = 0x0001F0D6;  // an interior cell
	constexpr std::uint32_t MOLOTOV = 0x001D412E;  // ExplosionMolotovCocktail
	constexpr std::uint32_t MOLOTOV_FIRE = 0x0023C9E6;  // FireHazardMolotov, its placed object
	constexpr std::uint32_t FRAG = 0x0000FA96;

	const Clock::time_point T0 = Clock::time_point{} + 1000s;

	Entry Blast(std::uint32_t a_handle, std::uint32_t a_base, std::uint32_t a_player, Clock::time_point a_at, float a_x = 0.0f, float a_y = 0.0f,
		float a_z = 0.0f, std::uint32_t a_space = COMMONWEALTH, float a_reach = 500.0f + FriendBlast::MARGIN)
	{
		return { .handle = a_handle, .base = a_base, .player = a_player, .kind = Kind::kExplosion, .at = a_at, .space = a_space, .x = a_x, .y = a_y, .z = a_z,
			.reach = a_reach };
	}

	Entry Fire(std::uint32_t a_handle, std::uint32_t a_base, std::uint32_t a_player, Clock::time_point a_at)
	{
		return { .handle = a_handle, .base = a_base, .player = a_player, .kind = Kind::kHazard, .at = a_at, .space = COMMONWEALTH };
	}
}

TEST("friend blasts: a friend's blast spares our player and our companions with friendly fire off, and hits them with it on")
{
	using FriendBlast::Credited;
	using FriendBlast::Spares;
	// Friendly fire off (GitHub #675: their grenade at our feet, their Molotov's fire, their cryo's cold).
	CHECK(Spares(FRIEND, false, Target::kOurPlayer));
	CHECK(Spares(FRIEND, false, Target::kOurCompanion));
	CHECK(!Spares(FRIEND, false, Target::kAnyoneElse));  // the enemies here die of it: their game's copy kills theirs
	CHECK(!Credited(FRIEND, false, Target::kOurPlayer));
	// Friendly fire on: it hurts us here, once (their game passes no blow of it on our stand-in), and is theirs.
	CHECK(!Spares(FRIEND, true, Target::kOurPlayer));
	CHECK(!Spares(FRIEND, true, Target::kOurCompanion));
	CHECK(Credited(FRIEND, true, Target::kOurPlayer));
	CHECK(Credited(FRIEND, true, Target::kOurCompanion));
	CHECK(!Credited(FRIEND, true, Target::kAnyoneElse));
	// No friend's (an NPC's, a trap's, a destructible's stage): it hurts everyone, as before, and is nobody's hit.
	for (const bool friendlyFire : { false, true }) {
		for (const auto target : { Target::kOurPlayer, Target::kOurCompanion, Target::kAnyoneElse }) {
			CHECK(!Spares(0, friendlyFire, target));
			CHECK(!Credited(0, friendlyFire, target));
		}
	}
}

TEST("friend blasts: only a young hazard nobody owns, made at runtime, can be a friend's leftover; only an unowned runtime blast a piece")
{
	using FriendBlast::MayBeLeftover;
	using FriendBlast::MayBePiece;
	using FriendBlast::Runtime;
	CHECK(Runtime(0xFF000ABC));
	CHECK(!Runtime(0x0001F0D6));
	CHECK(!Runtime(0x01000800));  // a plugin's reference
	CHECK(MayBeLeftover(false, 0xFF000ABC, 0.0f));
	CHECK(MayBeLeftover(false, 0xFF000ABC, FriendBlast::YOUNG));
	CHECK(!MayBeLeftover(false, 0xFF000ABC, FriendBlast::YOUNG + 0.5f));  // first seen old: it was burning before
	CHECK(!MayBeLeftover(true, 0xFF000ABC, 0.5f));    // our player's or an NPC's Molotov names its thrower
	CHECK(!MayBeLeftover(false, 0x0010ABCD, 0.5f));   // a plugin's own hazard (a fire placed in the world)
	CHECK(!MayBeLeftover(false, 0xFF000ABC, -1.0f));  // an age that is no age
	CHECK(MayBePiece(false, 0xFF000ABC));
	CHECK(!MayBePiece(true, 0xFF000ABC));  // one an actor set off here
	CHECK(!MayBePiece(false, 0x0001F0D6));
}

TEST("friend blasts: the book knows a friend's blast and what it placed by handle and record, while each is kept")
{
	Book book;
	CHECK(book.Empty());
	book.Add(Blast(0x100, MOLOTOV, FRIEND, T0));
	book.Add(Fire(0x101, MOLOTOV_FIRE, FRIEND, T0));
	CHECK(book.Size() == 2);
	CHECK(book.Of(0x100, MOLOTOV, T0 + 1s) == FRIEND);
	CHECK(book.Of(0x101, MOLOTOV_FIRE, T0 + 7s) == FRIEND);
	CHECK(!book.Of(0x101, FRAG, T0 + 1s));  // the handle given to something else since
	CHECK(!book.Of(0x102, MOLOTOV_FIRE, T0 + 1s));
	CHECK(!book.Of(0, MOLOTOV, T0));
	// The blast is asked about for its few seconds; its fire for as long as it can burn (a nuka grenade's radiation 30 s).
	CHECK(book.Of(0x100, MOLOTOV, T0 + FriendBlast::EXPLOSION_KEPT) == FRIEND);
	CHECK(!book.Of(0x100, MOLOTOV, T0 + FriendBlast::EXPLOSION_KEPT + 1s));
	CHECK(book.Of(0x101, MOLOTOV_FIRE, T0 + 30s) == FRIEND);
	CHECK(!book.Of(0x101, MOLOTOV_FIRE, T0 + FriendBlast::HAZARD_KEPT + 1s));
	CHECK(!book.Of(0x100, MOLOTOV, T0 - 1s));  // written down after the time asked about
	CHECK(book.Explosions(T0 + 1s).size() == 1);
	CHECK(book.Explosions(T0 + 11s).empty());
	book.Prune(T0 + 11s);
	CHECK(book.Size() == 1);  // the fire burns on
	book.Prune(T0 + FriendBlast::HAZARD_KEPT + 1s);
	CHECK(book.Empty());
}

TEST("friend blasts: the book replaces a handle written again, knows nobody's, ignores no handle, and keeps at most MAX")
{
	Book book;
	book.Add(Blast(0x100, FRAG, FRIEND, T0));
	book.Add(Blast(0x100, FRAG, OTHER_FRIEND, T0 + 1s));
	CHECK(book.Size() == 1);
	CHECK(book.Of(0x100, FRAG, T0 + 1s) == OTHER_FRIEND);
	book.Add(Blast(0, FRAG, FRIEND, T0));
	CHECK(book.Size() == 1);
	// One set off here for nobody's (an NPC's grenade a friend's game reported): known, and nobody's.
	book.Add(Blast(0x200, FRAG, 0, T0));
	CHECK(book.Size() == 2);
	CHECK(book.Of(0x200, FRAG, T0 + 1s) == 0u);
	CHECK(book.Explosions(T0 + 1s).size() == 2);
	book.Clear();
	for (std::uint32_t i = 0; i < FriendBlast::MAX + 10; ++i) {
		book.Add(Blast(0x1000 + i, FRAG, FRIEND, T0 + 1s));
	}
	CHECK(book.Size() == FriendBlast::MAX);
	CHECK(!book.Of(0x1000, FRAG, T0 + 2s));  // the oldest went first
	CHECK(book.Of(0x1000 + FriendBlast::MAX + 9, FRAG, T0 + 2s) == FRIEND);
	book.Clear();
	CHECK(book.Empty());
}

TEST("friend blasts: a leftover is told by a friend's blast of the last seconds whose reach covers it, in the same space")
{
	Book book;
	book.Add(Blast(0x100, MOLOTOV, FRIEND, T0, 1000.0f, 2000.0f, 50.0f));
	book.Add(Fire(0x101, MOLOTOV_FIRE, FRIEND, T0));  // a hazard is no blast to be beside
	// A fire its impact left, dropped to the ground below the blast.
	CHECK(book.Near(0, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 + 1s) == FRIEND);
	CHECK(book.Near(0, COMMONWEALTH, 1000.0f, 2000.0f + 500.0f + FriendBlast::MARGIN + 1.0f, 50.0f, T0 + 1s) == 0);  // beyond its reach
	CHECK(book.Near(0, VAULT, 1100.0f, 2000.0f, 0.0f, T0 + 1s) == 0);  // another space
	CHECK(book.Near(0, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 + FriendBlast::FRESH + 1s) == 0);  // too late to be its
	CHECK(book.Near(0, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 + 4s, FriendBlast::FRESH + 3s) == FRIEND);  // one first seen 3 s old
	CHECK(book.Near(0, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 - 1s) == 0);  // before it
	// A chain's next piece: the same record only.
	CHECK(book.Near(MOLOTOV, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 + 1s) == FRIEND);
	CHECK(book.Near(FRAG, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 + 1s) == 0);
	// A spot that is no number is nobody's.
	CHECK(book.Near(0, COMMONWEALTH, std::numeric_limits<float>::quiet_NaN(), 2000.0f, 0.0f, T0 + 1s) == 0);
	// The newest of two blasts there wins.
	book.Add(Blast(0x200, FRAG, OTHER_FRIEND, T0 + 1s, 1000.0f, 2000.0f, 50.0f));
	CHECK(book.Near(0, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 + 1500ms) == OTHER_FRIEND);
}

TEST("friend blasts: what is left beside a friend's blast and a blast of nobody's both is nobody's, whichever is newer")
{
	Book book;
	book.Add(Blast(0x100, FRAG, FRIEND, T0, 1000.0f, 2000.0f, 50.0f));
	CHECK(book.Near(FRAG, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 + 1s) == FRIEND);
	// A raider's grenade thrown back, reported by the friend's game and set off here for nobody's: a piece beside both,
	// and a fire beside both, hurt us as before.
	book.Add(Blast(0x200, FRAG, 0, T0 + 500ms, 1050.0f, 2000.0f, 50.0f));
	CHECK(book.Near(FRAG, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 + 1s) == 0u);
	CHECK(book.Near(0, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 + 1s) == 0u);
	// Beyond the NPC's reach, the friend's still covers it.
	CHECK(book.Near(0, COMMONWEALTH, 1000.0f - 740.0f, 2000.0f, 50.0f, T0 + 1s) == FRIEND);
	// The friend's blast newer than the one of nobody's: still nobody's.
	Book later;
	later.Add(Blast(0x300, MOLOTOV, 0, T0, 1050.0f, 2000.0f, 50.0f));
	later.Add(Blast(0x301, MOLOTOV, FRIEND, T0 + 500ms, 1000.0f, 2000.0f, 50.0f));
	CHECK(later.Near(0, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 + 1s) == 0u);
	CHECK(later.Near(MOLOTOV, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 + 1s) == 0u);
}

TEST("friend blasts: our own blast and what it leaves hurt our player and our companions, friendly fire off or on")
{
	using FriendBlast::Credited;
	using FriendBlast::Spares;
	constexpr std::uint32_t OURS = 0x400;       // our own Molotov's explosion: our player set it off, so the engine names us its owner
	constexpr std::uint32_t OUR_FIRE = 0x401;   // the fire it placed, or its impact left
	Book book;
	// Written down as nobody's when the engine deals its blows (FriendOfExplosion): never a friend's.
	book.Add(Blast(OURS, MOLOTOV, 0, T0, 1000.0f, 2000.0f, 50.0f));
	CHECK(book.Of(OURS, MOLOTOV, T0 + 100ms) == 0u);
	CHECK(!FriendBlast::MayBePiece(true, 0xFF000400));  // owned: never a friend's piece
	// A friend's grenade lands beside it a moment later: our fire there is still ours, before and after.
	CHECK(book.Near(0, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 + 200ms) == 0u);
	book.Add(Blast(0x500, FRAG, FRIEND, T0 + 300ms, 1100.0f, 2000.0f, 50.0f));
	CHECK(book.Near(0, COMMONWEALTH, 1100.0f, 2000.0f, 0.0f, T0 + 1s) == 0u);
	CHECK(!book.Of(OUR_FIRE, MOLOTOV_FIRE, T0 + 1s));  // not written down as anyone's: it is judged by the above
	// Nobody's spares nobody, whatever the rule: our blast hurts our player and our companion as in the plain game.
	for (const bool friendlyFire : { false, true }) {
		CHECK(!Spares(0, friendlyFire, Target::kOurPlayer));
		CHECK(!Spares(0, friendlyFire, Target::kOurCompanion));
		CHECK(!Credited(0, friendlyFire, Target::kOurPlayer));
	}
	// The friend's own grenade beside it, by its handle, is still theirs and still spares us with friendly fire off.
	CHECK(book.Of(0x500, FRAG, T0 + 1s) == FRIEND);
	CHECK(Spares(*book.Of(0x500, FRAG, T0 + 1s), false, Target::kOurPlayer));
}
