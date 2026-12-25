#include "Test.h"

#include "Protocol.h"
#include "ServerFixture.h"
#include "game/SneakRules.h"

#include <array>
#include <atomic>
#include <chrono>
#include <limits>
#include <map>
#include <optional>
#include <thread>
#include <vector>

// Sneaking as two (docs/DESIGN.md, "Sneaking as two"): the message, the server sending what an NPC has noticed to the one who
// sneaks alone and only from the game that runs it, and the rules: what is worth saying, a friend's numbers in the engine's
// sum, the runner's words and when they end, and where they count.

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using Protocol::Sneak;
	using Protocol::SneakSelf;
	using Steady = std::chrono::steady_clock;

	constexpr std::uint32_t  GUARD = 0x00012345;
	constexpr std::uint32_t  DOG = 0x00023456;
	const Steady::time_point T0 = Steady::time_point{} + 1h;

	const SneakSelf THIEF{ 8.0f, 60.0f, 0.5f, 12.0f, 25.0f, 0.5f, -5.0f, 0.5f, 0.0f, true, true, true };

	Sneak Seen(std::uint32_t a_player, std::vector<Protocol::SneakSight> a_npcs) { return { Sneak::kSeen, a_player, {}, std::move(a_npcs) }; }

	std::vector<Sneak> SentTo(Fixture& a_f, PeerId a_peer)
	{
		REQUIRE(a_f.fake->Settle());
		std::this_thread::sleep_for(100ms);
		std::vector<Sneak> out;
		for (const auto& packet : a_f.fake->Take(a_peer)) {
			if (Protocol::PeekType(packet) == MT::kSneak) {
				const auto msg = Protocol::DecodeSneak(packet);
				REQUIRE(msg);
				out.push_back(*msg);
			}
		}
		return out;
	}
}

// ---- the message ----

TEST("sneak message: both kinds read back as written")
{
	const Sneak self{ Sneak::kSelf, 3, THIEF, {} };
	CHECK(Protocol::DecodeSneak(Protocol::Encode(self)) == self);
	const auto seen = Seen(2, { { GUARD, 100 }, { DOG, -100 }, { GUARD, 0 } });
	CHECK(Protocol::DecodeSneak(Protocol::Encode(seen)) == seen);
	CHECK(Protocol::DecodeSneak(Protocol::Encode(Seen(2, {}))));
}

TEST("sneak message: no number, one past the most, an unknown kind, flag or level, an NPC of no id and a wrong length are refused")
{
	const auto refused = [](auto a_change) {
		auto self = THIEF;
		a_change(self);
		return !Protocol::DecodeSneak(Protocol::Encode(Sneak{ Sneak::kSelf, 1, self, {} }));
	};
	CHECK(refused([](SneakSelf& a_s) { a_s.sneak = std::numeric_limits<float>::quiet_NaN(); }));
	CHECK(refused([](SneakSelf& a_s) { a_s.moving = std::numeric_limits<float>::infinity(); }));
	CHECK(refused([](SneakSelf& a_s) { a_s.light = SneakSelf::MOST * 2; }));
	auto bytes = Protocol::Encode(Sneak{ Sneak::kSelf, 1, THIEF, {} });
	REQUIRE(bytes.back() == 7);
	bytes.back() = 8;
	CHECK(!Protocol::DecodeSneak(bytes));
	bytes.back() = 7;
	bytes.push_back(0);
	CHECK(!Protocol::DecodeSneak(bytes));
	bytes.resize(bytes.size() - 2);
	CHECK(!Protocol::DecodeSneak(bytes));

	CHECK(!Protocol::DecodeSneak(Protocol::Encode(Seen(2, { { 0, 5 } }))));
	auto level = Protocol::Encode(Seen(2, { { GUARD, 100 } }));
	REQUIRE(level.back() == 200);
	level.back() = 201;
	CHECK(!Protocol::DecodeSneak(level));
	level.back() = 254;
	CHECK(!Protocol::DecodeSneak(level));
	level.pop_back();
	CHECK(!Protocol::DecodeSneak(level));
	auto kind = Protocol::Encode(Seen(2, {}));
	kind[1] = 3;
	CHECK(!Protocol::DecodeSneak(kind));
}

// ---- the server ----

TEST("sneak server: how a player sneaks goes to the others by name, and to one who joins later")
{
	Fixture    f;
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	const auto bob = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(alice);
	REQUIRE(bob);
	f.fake->Deliver(1, Protocol::Encode(Sneak{ Sneak::kSelf, bob->playerId, THIEF, {} }));  // the server names the player
	const Sneak named{ Sneak::kSelf, alice->playerId, THIEF, {} };
	CHECK((SentTo(f, 2) == std::vector{ named }));
	CHECK(SentTo(f, 1).empty());
	REQUIRE(f.Join(3, Fixture::MakeHello("Cy")));
	CHECK((SentTo(f, 3) == std::vector{ named }));
}

TEST("sneak server: numbers said too often are not lost, the newest goes as soon as it may")
{
	Fixture f;
	f.HoldClock();
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	auto self = THIEF;
	for (int i = 1; i <= 20; ++i) {
		self.light = static_cast<float>(i);
		f.fake->Deliver(1, Protocol::Encode(Sneak{ Sneak::kSelf, 0, self, {} }));
	}
	CHECK(SentTo(f, 2).size() == 8);
	f.Advance(250ms);
	const auto late = SentTo(f, 2);
	REQUIRE(late.size() == 1);
	CHECK(late[0].self.light == 20.0f);
}

TEST("sneak server: what an NPC has noticed goes from the game that runs it to the one who sneaks alone")
{
	Fixture    f;
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	const auto bob = f.Join(2, Fixture::MakeHello("Bob"));
	const auto cy = f.Join(3, Fixture::MakeHello("Cy"));
	REQUIRE(alice);
	REQUIRE(bob);
	REQUIRE(cy);
	f.fake->Deliver(1, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { GUARD, Protocol::ClaimReason::kUnowned } }));
	REQUIRE(f.fake->Settle());
	// The dog is nobody's: Alice's word on it goes nowhere.
	f.fake->Deliver(1, Protocol::Encode(Seen(bob->playerId, { { GUARD, 40 }, { DOG, 40 } })));
	CHECK((SentTo(f, 2) == std::vector{ Seen(alice->playerId, { { GUARD, 40 } }) }));
	CHECK(SentTo(f, 1).empty());
	CHECK(SentTo(f, 3).empty());
	// One who does not run it knows nothing of it, and nobody is told of themselves or of a player there is not.
	f.fake->Deliver(3, Protocol::Encode(Seen(bob->playerId, { { GUARD, -40 } })));
	f.fake->Deliver(1, Protocol::Encode(Seen(alice->playerId, { { GUARD, -40 } })));
	f.fake->Deliver(1, Protocol::Encode(Seen(77, { { GUARD, -40 } })));
	CHECK(SentTo(f, 1).empty());
	CHECK(SentTo(f, 2).empty());
	CHECK(SentTo(f, 3).empty());
}

// ---- our own player ----

TEST("sneak rules: our numbers are said first and when they change by what an NPC would notice")
{
	SneakRules::SelfTeller teller;
	auto                   self = THIEF;
	CHECK(teller.Say(self));
	CHECK(!teller.Say(self));
	self.light += 2.0f;  // a fire flickers
	CHECK(!teller.Say(self));
	self.light += 1.0f;  // three from what was said, not from the last look
	CHECK(teller.Say(self));
	const auto worth = [&](auto a_change) {
		auto now = self;
		a_change(now);
		return SneakRules::Worth(self, now);
	};
	CHECK(worth([](SneakSelf& a_s) { a_s.agility += 1.0f; }));
	CHECK(worth([](SneakSelf& a_s) { a_s.sneak += 1.0f; }));
	CHECK(worth([](SneakSelf& a_s) { a_s.noise = 0.0f; }));
	CHECK(worth([](SneakSelf& a_s) { a_s.weight += 1.0f; }));
	CHECK(worth([](SneakSelf& a_s) { a_s.lightTimes = 1.0f; }));
	CHECK(worth([](SneakSelf& a_s) { a_s.lightPlus = 0.0f; }));
	CHECK(worth([](SneakSelf& a_s) { a_s.moving = 1.0f; }));
	CHECK(worth([](SneakSelf& a_s) { a_s.unseen = 75.0f; }));
	CHECK(worth([](SneakSelf& a_s) { a_s.lightFoot = false; }));
	CHECK(worth([](SneakSelf& a_s) { a_s.moves = false; }));
	CHECK(worth([](SneakSelf& a_s) { a_s.runs = false; }));
	teller.Clear();
	CHECK(teller.Say(self));  // a new session hears it anew
	CHECK(SneakRules::Sound(std::numeric_limits<float>::quiet_NaN(), 1.0f) == 1.0f);
	CHECK(SneakRules::Sound(1e9f, 1.0f) == SneakSelf::MOST);
}

// ---- the sum ----

TEST("sneak rules: the sum is given the friend's numbers for the stand-in's, and the observer's stay")
{
	const SneakRules::Asked standIn{ .agility = 5, .sneak = 0, .light = 50, .seenLight = 100, .weight = 40, .noise = 1, .visibility = 0.5f, .sightRange = 1000, .moving = true, .running = true, .sneaking = true };
	const auto              thief = SneakRules::Theirs(THIEF, standIn);
	// The light: 25 on them, twice that for this observer's eyes, half of it for their perk, and 5 less.
	CHECK((thief == SneakRules::Asked{ .agility = 8, .sneak = 60, .light = 25, .seenLight = 20, .weight = 12, .noise = 0.5f, .visibility = 0.5f, .sightRange = 1000, .sneaking = true }));

	// Standing, a light foot is noticed moving, as the engine has it.
	auto standing = standIn;
	standing.sneaking = false;
	CHECK(SneakRules::Theirs(THIEF, standing).moving);
	CHECK(!SneakRules::Theirs(THIEF, standing).running);

	// One with no perks and the same gear: nothing changes, but for a stand-in unseen a moment longer than its friend.
	auto plain = standIn;
	plain.unseen = true;
	const SneakSelf same{ .agility = 5, .noise = 1, .weight = 40, .light = 50, .moves = true, .runs = true };
	const auto      theirs = SneakRules::Theirs(same, plain);
	CHECK(theirs == standIn);

	// Half invisible: seen half as well, half as far. Wholly: the engine's own way.
	auto veiled = same;
	veiled.unseen = 50.0f;
	CHECK(SneakRules::Theirs(veiled, standIn).visibility == 0.25f);
	CHECK(SneakRules::Theirs(veiled, standIn).sightRange == 500.0f);
	CHECK(!SneakRules::Theirs(veiled, standIn).unseen);
	veiled.unseen = 100.0f;
	CHECK(SneakRules::Theirs(veiled, standIn).unseen);
	CHECK(SneakRules::Theirs(veiled, standIn).sightRange == 1000.0f);

	// A stand-in in the dark: the friend's light as it is, never below none.
	auto dark = standIn;
	dark.light = dark.seenLight = 0.0f;
	CHECK(SneakRules::Theirs(same, dark).seenLight == 50.0f);
	auto perk = same;
	perk.lightPlus = -500.0f;
	CHECK(SneakRules::Theirs(perk, standIn).seenLight == 0.0f);
}

TEST("sneak rules: a friend who walks or runs is noticed as one who does, though their stand-in goes at no speed")
{
	const SneakRules::Asked standIn{ .agility = 5, .light = 50, .seenLight = 50, .visibility = 1, .sightRange = 1000, .sneaking = true };
	SneakSelf               walks{ .agility = 5, .light = 50, .moves = true };
	CHECK(SneakRules::Theirs(walks, standIn).moving);
	CHECK(!SneakRules::Theirs(walks, standIn).running);
	walks.runs = true;
	CHECK(SneakRules::Theirs(walks, standIn).running);

	// And one who stands is not, should the stand-in still be on its way.
	auto going = standIn;
	going.moving = going.running = true;
	const SneakSelf stands{ .agility = 5, .light = 50 };
	CHECK(!SneakRules::Theirs(stands, going).moving);
	CHECK(!SneakRules::Theirs(stands, going).running);

	// Both come through the table the engine's threads read.
	SneakRules::Friends friends;
	const std::array    one{ SneakRules::Friends::Entry{ 0xFF000801, walks } };
	friends.Assign(one);
	CHECK(friends.Of(0xFF000801) == walks);
}

TEST("sneak rules: the friends' table is found by the stand-in, and one who left is gone")
{
	SneakRules::Friends friends;
	auto                other = THIEF;
	other.sneak = 20.0f;
	const std::array both{ SneakRules::Friends::Entry{ 0xFF000801, THIEF }, SneakRules::Friends::Entry{ 0xFF000802, other } };
	friends.Assign(both);
	CHECK(friends.Of(0xFF000801) == THIEF);
	CHECK(friends.Of(0xFF000802) == other);
	CHECK(!friends.Of(0));
	CHECK(!friends.Of(0xFF000803));
	friends.Assign(std::span{ both }.last(1));
	CHECK(!friends.Of(0xFF000801));
	CHECK(friends.Of(0xFF000802) == other);
	friends.Assign({});
	CHECK(!friends.Of(0xFF000802));
}

TEST("sneak rules: a reader on another thread never has half of one friend's numbers and half of another's")
{
	SneakRules::Friends friends;
	std::atomic<bool>   stop{ false };
	std::atomic<int>    torn{ 0 }, read{ 0 };
	const auto          filled = [](float a_v) { return SneakSelf{ a_v, a_v, a_v, a_v, a_v, a_v, a_v, a_v, a_v, false }; };
	std::thread         reader{ [&] {
        while (!stop.load()) {
            if (const auto self = friends.Of(1)) {
                read.fetch_add(1);
                torn.fetch_add(*self == filled(self->sneak) ? 0 : 1);
            }
        }
	} };
	for (int i = 0; i < 200000 || (read.load() == 0 && i < 50000000); ++i) {
		const SneakRules::Friends::Entry entry{ 1, filled(static_cast<float>(i % 100)) };
		friends.Assign({ &entry, 1 });
	}
	stop.store(true);
	reader.join();
	CHECK(read.load() > 0);
	CHECK(torn.load() == 0);
}

// ---- who counts ----

TEST("sneak rules: the dead, companions, tamed creatures and those kept off the hidden line say nothing of who is seen")
{
	using SneakRules::Counts;
	CHECK(Counts({}));
	CHECK(!Counts({ .dead = true }));
	CHECK(!Counts({ .teammate = true }));
	CHECK(!Counts({ .commanded = true }));
	CHECK(!Counts({ .keptOffLine = true }));
}

// ---- the game that runs the NPC ----

TEST("sneak rules: a level is said when it is news, and again every two seconds")
{
	SneakRules::Watch watch;
	CHECK(watch.Look(2, GUARD, -20, T0) == std::int8_t{ -20 });
	CHECK(!watch.Look(2, GUARD, -15, T0 + 250ms));
	CHECK(watch.Look(3, GUARD, -15, T0 + 250ms) == std::int8_t{ -15 });  // another friend's own
	CHECK(watch.Look(2, GUARD, 1, T0 + 500ms) == std::int8_t{ 1 });      // noticed: at once, however little
	CHECK(watch.Look(2, GUARD, 0, T0 + 750ms) == std::int8_t{ 0 });      // and lost again
	CHECK(watch.Look(2, GUARD, -10, T0 + 1000ms) == std::int8_t{ -10 });
	CHECK(!watch.Look(2, GUARD, -10, T0 + 2750ms));
	CHECK(watch.Look(2, GUARD, -10, T0 + 3000ms) == std::int8_t{ -10 });
	CHECK(watch.Look(2, GUARD, 5000, T0 + 3250ms) == std::int8_t{ 100 });
}

TEST("sneak rules: the engine's empty answer is no word until it stands three times in a row")
{
	SneakRules::Watch watch;
	CHECK(!watch.Look(2, GUARD, SneakRules::NO_LEVEL, T0));
	CHECK(!watch.Look(2, GUARD, SneakRules::NO_LEVEL, T0 + 250ms));
	CHECK(watch.Look(2, GUARD, 30, T0 + 500ms) == std::int8_t{ 30 });
	CHECK(!watch.Look(2, GUARD, SneakRules::NO_LEVEL, T0 + 750ms));
	CHECK(!watch.Look(2, GUARD, SneakRules::NO_LEVEL, T0 + 1000ms));
	CHECK(watch.Look(2, GUARD, SneakRules::NO_LEVEL, T0 + 1250ms) == std::int8_t{ -100 });  // too far off to notice anybody
	// Not looked at for a while (they stood up): said anew when they sneak again.
	watch.Forget(T0 + 1500ms);
	CHECK(watch.Size() == 1u);
	watch.Forget(T0 + 2s);
	CHECK(watch.Size() == 0u);
	CHECK(watch.Look(2, GUARD, -99, T0 + 2100ms) == std::int8_t{ -99 });
}

TEST("sneak rules: a friend's companion is said to count for nothing, once while it stays so, and at once when it changes")
{
	using Protocol::SNEAK_ASIDE;
	const auto msg = Seen(2, { { GUARD, SNEAK_ASIDE }, { 0x777, 100 } });
	CHECK(Protocol::DecodeSneak(Protocol::Encode(msg)) == msg);

	SneakRules::Watch watch;
	CHECK(watch.Look(2, GUARD, 100, T0) == std::int8_t{ 100 });
	CHECK(watch.Look(2, GUARD, SNEAK_ASIDE, T0 + 250ms) == SNEAK_ASIDE);  // recruited
	CHECK(!watch.Look(2, GUARD, SNEAK_ASIDE, T0 + 500ms));
	CHECK(watch.Look(2, GUARD, SNEAK_ASIDE, T0 + 2250ms) == SNEAK_ASIDE);
	CHECK(watch.Look(2, GUARD, 100, T0 + 2500ms) == std::int8_t{ 100 });  // sent home

	// The copy at our side: left out of the line's look, no word for a sneak attack, and never the highest there is.
	SneakRules::Sights                                             sights;
	const std::vector<std::pair<std::uint32_t, std::int8_t>> both{ { 0x12345, SNEAK_ASIDE }, { 0x777, std::int8_t{ -30 } } };
	sights.Assign(both);
	sights.Assign(both);
	CHECK(sights.Aside(0x12345));
	CHECK(!sights.Aside(0x777));
	CHECK(!sights.Aside(0));
	CHECK(!sights.Of(0x12345));
	CHECK(sights.Most() == -30);
	sights.Assign(std::span{ both }.first(1));
	CHECK(!sights.Most());
	sights.Assign({});
	CHECK(!sights.Aside(0x12345));
}

// ---- the one who sneaks ----

TEST("sneak rules: a word ends at once when its NPC changes hands or its runner leaves, and by itself when it is not said again")
{
	SneakRules::Words                        words;
	std::map<std::uint32_t, std::uint32_t> runners{ { GUARD, 1 }, { DOG, 3 } };
	const auto live = [&](Steady::time_point a_now) {
		return words.Live(a_now, [&](std::uint32_t a_ref) { return runners[a_ref]; });
	};
	using Live = std::vector<std::pair<std::uint32_t, std::int8_t>>;
	words.Heard(Seen(1, { { GUARD, -30 } }), T0);
	words.Heard(Seen(3, { { DOG, 50 } }), T0);
	CHECK((live(T0) == Live{ { GUARD, -30 }, { DOG, 50 } }));

	runners[GUARD] = 3;  // changed hands
	CHECK((live(T0 + 10ms) == Live{ { DOG, 50 } }));
	runners[GUARD] = 1;  // and back: the old word does not come back with it
	CHECK((live(T0 + 20ms) == Live{ { DOG, 50 } }));
	words.Heard(Seen(3, { { GUARD, 10 } }), T0 + 30ms);  // a late word of one who no longer runs it
	CHECK((live(T0 + 40ms) == Live{ { DOG, 50 } }));
	runners[DOG] = 0;  // its runner left: nobody's
	CHECK(live(T0 + 50ms).empty());

	words.Heard(Seen(1, { { GUARD, -30 } }), T0 + 1s);
	CHECK(live(T0 + 6s).size() == 1u);
	CHECK(live(T0 + 6s + 1ms).empty());
	static_assert(SneakRules::KEEP > 2 * SneakRules::SAY_AGAIN);  // one said late does not end it
}

TEST("sneak rules: the copies' table keeps each level with its own copy")
{
	SneakRules::Sights                                    sights;
	const std::vector<std::pair<std::uint32_t, std::int8_t>> two{ { 0x12345, std::int8_t{ -30 } }, { 0xFF000900, std::int8_t{ 100 } } };
	sights.Assign(two);
	CHECK(sights.Of(0x12345) == -30);
	CHECK(sights.Of(0xFF000900) == 100);
	CHECK(sights.Most() == 100);
	CHECK(!sights.Of(0));
	CHECK(!sights.Of(0x12346));
	const std::vector<std::pair<std::uint32_t, std::int8_t>> next{ { 0xFF000900, std::int8_t{ 0 } }, { 0x777, std::int8_t{ 1 } } };
	sights.Assign(next);
	CHECK(!sights.Of(0x12345));
	CHECK(sights.Of(0xFF000900) == 0);
	CHECK(sights.Of(0x777) == 1);
	sights.Assign({});
	CHECK(!sights.Of(0x777));
	CHECK(!sights.Most());
	const std::vector<std::pair<std::uint32_t, std::int8_t>> hidden{ { 0x12345, std::int8_t{ -60 } }, { 0x777, std::int8_t{ -30 } } };
	sights.Assign(hidden);
	CHECK(sights.Most() == -30);
}

TEST("sneak rules: a sneak attack goes by the runner's word, and the hidden line by whichever noticed more")
{
	// The copy here noticed nobody, the real one has: no bonus. The other way round, the bonus.
	CHECK(SneakRules::ForSneakAttack(SneakRules::NO_LEVEL, 40) == 40);
	CHECK(SneakRules::ForSneakAttack(40, -5) == -5);
	CHECK(SneakRules::ForSneakAttack(40, std::nullopt) == 40);  // no word: as before
	CHECK(SneakRules::ForEye(-20, 40) == 40);
	CHECK(SneakRules::ForEye(40, -20) == 40);  // a witness here sees them: the line never says hidden
	CHECK(SneakRules::ForEye(-20, std::nullopt) == -20);
}
