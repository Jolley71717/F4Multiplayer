// A creature's grab of a player: when it may be played, how it ends (src/game/PlayerGrabs.h), and what the server passes on
// (kReportPlayerGrab, kPlayerGrab).

#include "ServerFixture.h"
#include "Test.h"
#include "game/PlayerGrabs.h"

#include <format>

using namespace TestServer;
using namespace std::chrono_literals;
using PlayerGrabs::Next;
using PlayerGrabs::Now;
using PlayerGrabs::Over;
using PlayerGrabs::Player;
using PlayerGrabs::Playing;
using PlayerGrabs::Step;
using PlayerGrabs::Watch;
using PlayerGrabs::WhyNot;

namespace
{
	constexpr std::uint32_t CLAW = 0x0001F001;
	constexpr std::uint32_t OTHER = 0x0001F002;
	constexpr std::uint32_t GRAB = 0x001A6D8F;

	const PlayerGrabs::Clock::time_point T0{ 100s };

	Now Marked(bool a_marked) { return { .marked = a_marked }; }

	// A grab seen running since T0.
	Playing Running()
	{
		Playing grab{ .replay = { T0 } };
		(void)Next(grab, Marked(true), T0 + 100ms);
		return grab;
	}
}

TEST("grabs: our player is grabbed only while free to be, and not again right after")
{
	CHECK(!WhyNot({}));
	for (const auto flag : { &Player::dead, &Player::down, &Player::opening, &Player::paused, &Player::vats, &Player::talking, &Player::furniture, &Player::powerArmor }) {
		Player player;
		player.*flag = true;
		CHECK(WhyNot(player) != nullptr);
	}
	CHECK(WhyNot({ .inWorld = false }) != nullptr);
	CHECK(WhyNot({ .sinceLast = PlayerGrabs::BETWEEN - 1ms }) != nullptr);
	CHECK(!WhyNot({ .sinceLast = PlayerGrabs::BETWEEN }));
}

TEST("grabs: one plays while its mark is on, and is let go as it goes")
{
	Playing grab{ .replay = { T0 } };
	CHECK(Next(grab, Marked(false), T0 + 100ms) == Step::kPlay);  // the start takes a frame or so
	CHECK(Next(grab, Marked(true), T0 + 200ms) == Step::kPlay);
	CHECK(Next(grab, Marked(true), T0 + 4s) == Step::kPlay);
	CHECK(Next(grab, Marked(false), T0 + 4100ms) == Step::kLetGo);
}

TEST("grabs: one that never begins, or runs too long, is broken off")
{
	Playing never{ .replay = { T0 } };
	CHECK(Next(never, Marked(false), T0 + KillMoves::START_WAIT) == Step::kPlay);
	CHECK(Next(never, Marked(false), T0 + KillMoves::START_WAIT + 1ms) == Step::kBreak);

	auto tooLong = Running();
	CHECK(Next(tooLong, Marked(true), T0 + KillMoves::MAX_RUN) == Step::kPlay);
	CHECK(Next(tooLong, Marked(true), T0 + KillMoves::MAX_RUN + 1ms) == Step::kBreak);
}

TEST("grabs: after the runner's ended by itself ours may play on a little, after a broken one not at all")
{
	auto itself = Running();
	itself.over = Over::kItself;
	itself.overAt = T0 + 2s;
	CHECK(Next(itself, Marked(true), T0 + 2s) == Step::kPlay);
	CHECK(Next(itself, Marked(true), T0 + 2s + PlayerGrabs::RUN_ON - 1ms) == Step::kPlay);
	auto ends = itself;
	CHECK(Next(ends, Marked(false), T0 + 3s) == Step::kLetGo);
	CHECK(Next(itself, Marked(true), T0 + 2s + PlayerGrabs::RUN_ON) == Step::kBreak);

	auto cut = Running();
	cut.over = Over::kCut;
	cut.overAt = T0 + 2s;
	CHECK(Next(cut, Marked(true), T0 + 2s) == Step::kBreak);
	// Before its mark was seen, too: the engine may be about to start it.
	Playing early{ .replay = { T0 }, .over = Over::kCut, .overAt = T0 + 50ms };
	CHECK(Next(early, Marked(false), T0 + 50ms) == Step::kBreak);
}

TEST("grabs: one ends at once when the attacker, the victim, its runner or the game that runs it is gone")
{
	for (const auto flag : { &Now::attackerThere, &Now::victimThere, &Now::sameRunner, &Now::runnerThere }) {
		auto grab = Running();
		auto now = Marked(true);
		CHECK(Next(grab, now, T0 + 1s) == Step::kPlay);
		now.*flag = false;
		CHECK(Next(grab, now, T0 + 1s) == Step::kBreak);
	}
}

TEST("grabs: the runner says whether its own ended by itself or was cut off")
{
	const auto started = [] {
		KillMoves::Replay replay{ T0 };
		CHECK(Watch(replay, Marked(true), T0) == Over::kNot);
		return replay;
	};
	auto itself = started();
	CHECK(Watch(itself, Marked(true), T0 + 2s) == Over::kNot);
	CHECK(Watch(itself, { .marked = false, .stopped = true }, T0 + 3s) == Over::kItself);

	for (const auto flag : { &Now::attackerThere, &Now::victimThere, &Now::sameRunner }) {
		auto cut = started();
		// The engine takes the mark off as the attacker dies: still cut off, not ended.
		auto now = Marked(false);
		now.stopped = true;
		now.*flag = false;
		CHECK(Watch(cut, now, T0 + 1s) == Over::kCut);
	}
	auto tooLong = started();
	CHECK(Watch(tooLong, Marked(true), T0 + KillMoves::MAX_RUN + 1ms) == Over::kCut);
}

TEST("grabs: one whose mark goes with no word of its clip was cut off, and the friend's ends with it")
{
	// A Deathclaw let go in the runner's game: the engine took the pair apart after 150 ms, and no blow ever came.
	KillMoves::Replay early{ T0 };
	CHECK(Watch(early, Marked(true), T0 + 50ms) == Over::kNot);
	const auto over = Watch(early, Marked(false), T0 + 150ms);
	CHECK(over == Over::kCut);

	auto friends = Running();
	friends.over = over;
	friends.overAt = T0 + 200ms;
	CHECK(Next(friends, Marked(true), T0 + 200ms) == Step::kBreak);

	// Late, too: the length says nothing, the clip does. While the mark is still on, its word alone ends nothing.
	KillMoves::Replay late{ T0 };
	CHECK(Watch(late, { .marked = true, .stopped = true }, T0 + 3s) == Over::kNot);
	KillMoves::Replay silent = late;
	CHECK(Watch(silent, Marked(false), T0 + 4s) == Over::kCut);
	CHECK(Watch(late, { .marked = false, .stopped = true }, T0 + 4s) == Over::kItself);
}

TEST("grabs: a first-person move on the runner's own player is shown to the friends as its third-person partner")
{
	CHECK(PlayerGrabs::ThirdPersonEvent("pa_BloodbugHumanSyphon1stP_Bloodbug") == "pa_BloodbugHumanSyphon3rdP_Bloodbug");
	CHECK(PlayerGrabs::ThirdPersonEvent("pa_DeathclawPAPushDownSwipe1stP") == "pa_DeathclawPAPushDownSwipe3rdP");
	CHECK(PlayerGrabs::ThirdPersonEvent("pa_PairedDeathclawRaiderGrabHeadThrow").empty());  // shown as it is
	CHECK(PlayerGrabs::ThirdPersonEvent("").empty());
}

TEST("grabs: a mark left on our player after one is found, another animation's later is not taken for it")
{
	CHECK(PlayerGrabs::After(false, 0ms) == PlayerGrabs::Left::kFine);
	CHECK(PlayerGrabs::After(true, 0ms) == PlayerGrabs::Left::kWait);
	CHECK(PlayerGrabs::After(true, PlayerGrabs::CHECK_FOR) == PlayerGrabs::Left::kStuck);
	// Off once: the watch is over (GrabSync::Frame), whatever comes after.
	CHECK(PlayerGrabs::After(false, PlayerGrabs::CHECK_FOR) == PlayerGrabs::Left::kFine);
}

TEST("grabs: an end is for the grab with its number, of the player who said so")
{
	using PlayerGrabs::Name;
	CHECK((Name{ 2, 7 } == Name{ 2, 7 }));
	CHECK((Name{ 2, 7 } != Name{ 2, 8 }));
	CHECK((Name{ 2, 7 } != Name{ 3, 7 }));
}

TEST("grabs: the message takes only a whole one")
{
	const Protocol::PlayerGrab good{ 1, CLAW, 2, GRAB, 7, 1 };
	const auto                 reads = [](const Protocol::PlayerGrab& a_grab) { return Protocol::DecodePlayerGrab(Protocol::Encode(a_grab, MT::kReportPlayerGrab)).has_value(); };
	CHECK(Protocol::DecodePlayerGrab(Protocol::Encode(good, MT::kPlayerGrab)) == good);
	const auto with = [&](auto a_change) {
		auto grab = good;
		a_change(grab);
		return reads(grab);
	};
	CHECK(!with([](auto& a_grab) { a_grab.attacker = 0; }));
	CHECK(!with([](auto& a_grab) { a_grab.victim = 0; }));
	CHECK(!with([](auto& a_grab) { a_grab.idle = 0xFF000001; }));
	CHECK(!with([](auto& a_grab) { a_grab.number = 0; }));
	CHECK(!with([](auto& a_grab) { a_grab.over = 4; }));
}

TEST("server grabs: passed on from the game that runs the attacker, near its victim, and its end always")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	const auto mallory = JoinAs(f, 3, "Mallory");
	const auto at = [&](PeerId a_peer, float a_x) {
		Protocol::PlayerState state;
		state.worldspace = 0x3C;
		state.x = a_x;
		f.fake->Deliver(a_peer, Protocol::Encode(state));
	};
	at(1, 0.0f);
	at(2, 300.0f);
	at(3, -90000.0f);  // across the map
	const auto claim = [&](PeerId a_peer, std::uint32_t a_ref) {
		f.fake->Deliver(a_peer, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, Protocol::ClaimReason::kUnowned } }));
	};
	claim(1, CLAW);
	claim(3, OTHER);
	Clear(f, { 1, 2, 3 });
	const auto say = [&](PeerId a_peer, std::uint32_t a_attacker, std::uint32_t a_victim, std::uint8_t a_over = 0) {
		f.fake->Deliver(a_peer, Protocol::Encode(Protocol::PlayerGrab{ 999, a_attacker, a_victim, GRAB, 7, a_over }, MT::kReportPlayerGrab));
	};

	// Alice's Deathclaw grabs Bob: Bob and Mallory hear it, with Alice's id.
	say(1, CLAW, bob);
	const auto toBob = Decoded(Received(f, 2), MT::kPlayerGrab, Protocol::DecodePlayerGrab);
	REQUIRE(toBob.size() == 1);
	CHECK((toBob[0] == Protocol::PlayerGrab{ alice, CLAW, bob, GRAB, 7, 0 }));
	CHECK(Count(Received(f, 3), MT::kPlayerGrab) == 1);
	CHECK(Count(Received(f, 1), MT::kPlayerGrab) == 0);
	Clear(f, { 1, 2, 3 });

	// Her own player, grabbed by her own Deathclaw: Bob and Mallory see it, too.
	say(1, CLAW, alice);
	const auto own = Decoded(Received(f, 2), MT::kPlayerGrab, Protocol::DecodePlayerGrab);
	REQUIRE(own.size() == 1);
	CHECK((own[0] == Protocol::PlayerGrab{ alice, CLAW, alice, GRAB, 7, 0 }));
	CHECK(Count(Received(f, 3), MT::kPlayerGrab) == 1);
	CHECK(Count(Received(f, 1), MT::kPlayerGrab) == 0);
	Clear(f, { 1, 2, 3 });

	// Not by an NPC someone else runs, not from across the map, not of nobody.
	say(2, CLAW, alice);
	say(3, OTHER, bob);
	say(1, CLAW, 77);
	CHECK(Count(Received(f, 1), MT::kPlayerGrab) == 0);
	CHECK(Count(Received(f, 2), MT::kPlayerGrab) == 0);
	CHECK(Count(Received(f, 3), MT::kPlayerGrab) == 0);
	CHECK(f.LoggedSoon(std::format("refused player {}'s grab by an NPC they don't run", bob)));
	CHECK(f.LoggedSoon(std::format("refused player {}'s grab far from its victim", mallory)));

	// Killed in the middle of it: no new one begins, but its end still gets there.
	f.fake->Deliver(1, Protocol::Encode(Protocol::ActorDeath{ CLAW, 999, true }, MT::kReportDeath));
	claim(1, CLAW);  // its body may be claimed again
	Clear(f, { 1, 2, 3 });
	say(1, CLAW, bob);
	CHECK(Count(Received(f, 2), MT::kPlayerGrab) == 0);
	say(1, CLAW, bob, 2);
	const auto over = Decoded(Received(f, 2), MT::kPlayerGrab, Protocol::DecodePlayerGrab);
	REQUIRE(over.size() == 1);
	CHECK(over[0].over == 2);
	CHECK(over[0].playerId == alice);
}
