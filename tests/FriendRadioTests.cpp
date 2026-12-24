// The radio on a friend's Pip-Boy, heard from their stand-in (src/game/FriendRadio.h), and the server's table of them
// (RadioBook::PipBoys).

#include "Test.h"

#include "RadioBook.h"
#include "game/FriendRadio.h"

#include <map>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using FriendRadio::StandIn;
	using Protocol::RadioState;

	constexpr float CITY = 98.1f;
	constexpr float CLASSICAL = 91.4f;
	constexpr float HALF = 0.5f;  // iFriendRadioVolume

	// The game's receivers. A call that changes nothing, or takes away what isn't there, is a fault.
	struct Game
	{
		std::map<std::uint32_t, float> radios;
		int                            calls = 0;
		float                          volume = 0.0f;

		void Add(std::uint32_t a_handle, float a_frequency, float a_volume)
		{
			++calls;
			CHECK(a_volume > 0.0f);
			volume = a_volume;
			CHECK(!radios.contains(a_handle) || radios[a_handle] != a_frequency);
			radios[a_handle] = a_frequency;
		}
		void Remove(std::uint32_t a_handle)
		{
			++calls;
			CHECK(radios.erase(a_handle) == 1u);
		}
	};

	using Radios = std::map<std::uint32_t, float>;
}

TEST("friend radio: a stand-in plays its player's station while it is drawn, called once for each change")
{
	Game                game;
	FriendRadio::Radios friends;
	friends.OnWord(2, true, CITY);
	CHECK(friends.Tuned() == 1u);
	friends.Frame(game, {}, {}, HALF);  // no stand-in yet
	CHECK(game.calls == 0);
	friends.Frame(game, { { 2, 20, 100.0f }, { 3, 30, 50.0f } }, {}, HALF);
	CHECK((game.radios == Radios{ { 20, CITY } }));  // player 3's is off
	CHECK(friends.IsOurs(20));
	CHECK(!friends.IsOurs(30));
	friends.Frame(game, { { 2, 20, 120.0f } }, {}, HALF);
	CHECK(game.calls == 1);
	friends.OnWord(2, true, CLASSICAL);
	friends.Frame(game, { { 2, 20, 120.0f } }, {}, HALF);
	CHECK((game.radios == Radios{ { 20, CLASSICAL } }));
	CHECK(game.calls == 2);
	friends.Frame(game, { { 2, 21, 120.0f } }, {}, HALF);  // another stand-in: in power armor now
	CHECK((game.radios == Radios{ { 21, CLASSICAL } }));
	CHECK(!friends.IsOurs(20));
	friends.Frame(game, { { 2, 0, 120.0f } }, {}, HALF);  // not drawn
	CHECK(game.radios.empty());
	friends.Frame(game, { { 2, 21, 120.0f } }, {}, HALF);
	CHECK(game.radios.size() == 1u);
	friends.OnWord(2, false, 0.0f);
	friends.Frame(game, { { 2, 21, 120.0f } }, {}, HALF);
	CHECK(game.radios.empty());
	CHECK(friends.Playing() == 0u);
}

TEST("friend radio: a new stand-in with the handle of one that is gone gets its own radio")
{
	Game                game;
	FriendRadio::Radios friends;
	friends.OnWord(2, true, CITY);
	friends.OnWord(3, true, CLASSICAL);
	friends.Frame(game, { { 3, 20, 100.0f } }, {}, HALF);
	friends.Frame(game, { { 2, 20, 100.0f } }, {}, HALF);
	CHECK((game.radios == Radios{ { 20, CITY } }));
}

TEST("friend radio: silent while our own radio, or one near us, plays that frequency")
{
	Game                       game;
	FriendRadio::Radios        friends;
	const std::vector<StandIn> near = { { 2, 20, 100.0f }, { 3, 30, 100.0f } };
	friends.OnWord(2, true, CITY);
	friends.OnWord(3, true, CLASSICAL);
	friends.Frame(game, near, { CITY }, HALF);
	CHECK((game.radios == Radios{ { 30, CLASSICAL } }));
	friends.Frame(game, near, {}, HALF);
	CHECK(game.radios.size() == 2u);
	friends.Frame(game, near, { CLASSICAL }, HALF);
	CHECK((game.radios == Radios{ { 20, CITY } }));
}

TEST("friend radio: the nearest three play, none too far off, and two as near don't take turns")
{
	Game                game;
	FriendRadio::Radios friends;
	for (std::uint32_t player = 2; player < 7; ++player) {
		friends.OnWord(player, true, CITY);
	}
	friends.Frame(game, { { 2, 20, 900.0f }, { 3, 30, 100.0f }, { 4, 40, 200.0f }, { 5, 50, 300.0f }, { 6, 60, 9000.0f } }, {}, HALF);
	CHECK((game.radios == Radios{ { 30, CITY }, { 40, CITY }, { 50, CITY } }));
	const int before = game.calls;
	friends.Frame(game, { { 2, 20, 290.0f }, { 5, 50, 300.0f }, { 3, 30, 100.0f }, { 4, 40, 200.0f } }, {}, HALF);
	CHECK(game.calls == before);
	friends.Frame(game, { { 2, 20, 290.0f }, { 5, 50, 700.0f }, { 3, 30, 100.0f }, { 4, 40, 200.0f } }, {}, HALF);
	CHECK((game.radios == Radios{ { 20, CITY }, { 30, CITY }, { 40, CITY } }));
	friends.Frame(game, { { 2, 20, 2700.0f }, { 3, 30, 2900.0f }, { 4, 40, 200.0f }, { 6, 60, 2600.0f } }, {}, HALF);
	CHECK((game.radios == Radios{ { 20, CITY }, { 40, CITY } }));  // one that plays goes a little further than one that begins
}

TEST("friend radio: a load takes every radio away and they come back after it, the session's end forgets them")
{
	Game                       game;
	FriendRadio::Radios        friends;
	const std::vector<StandIn> near = { { 2, 20, 100.0f } };
	friends.OnWord(2, true, CITY);
	friends.Frame(game, near, {}, HALF);
	friends.Clear(game);
	CHECK(game.radios.empty());
	CHECK(!friends.IsOurs(20));
	friends.Frame(game, near, {}, HALF);
	CHECK(game.radios.size() == 1u);
	friends.Clear(game);
	friends.Forget();
	friends.Frame(game, near, {}, HALF);
	CHECK(game.radios.empty());
}

TEST("friend radio: a stand-in about to be deleted loses its radio first, and only that one")
{
	Game                       game;
	FriendRadio::Radios        friends;
	const std::vector<StandIn> near = { { 2, 20, 100.0f }, { 3, 30, 100.0f } };
	friends.OnWord(2, true, CITY);
	friends.OnWord(3, true, CITY);
	friends.Frame(game, near, {}, HALF);
	friends.BeforeDelete(game, 20);
	CHECK((game.radios == Radios{ { 30, CITY } }));
	friends.BeforeDelete(game, 20);  // nothing of it left to take away
	friends.BeforeDelete(game, 0);   // one that was never made
	CHECK(game.radios.size() == 1u);
	friends.Frame(game, { { 2, 21, 100.0f }, { 3, 30, 100.0f } }, {}, HALF);  // the new one plays on
	CHECK((game.radios == Radios{ { 21, CITY }, { 30, CITY } }));
}

TEST("friend radio: our player's volume holds for every one, changed at once, and at 0 there is none")
{
	Game                       game;
	FriendRadio::Radios        friends;
	const std::vector<StandIn> near = { { 2, 20, 100.0f } };
	friends.OnWord(2, true, CITY);
	friends.Frame(game, near, {}, 0.0f);
	CHECK(game.radios.empty());
	friends.Frame(game, near, {}, HALF);
	CHECK(game.volume == HALF);
	friends.Frame(game, near, {}, 1.0f);
	CHECK(game.volume == 1.0f);
	CHECK(game.radios.size() == 1u);
	friends.Frame(game, near, {}, 0.0f);
	CHECK(game.radios.empty());
	CHECK(friends.Playing() == 0u);
}

TEST("friend radio: our own is told off at once, and a frequency once the dial rests")
{
	FriendRadio::Own own;
	const auto       start = FriendRadio::Clock::time_point{} + 1h;
	CHECK(!own.Say(false, CITY, start));  // off is what the others take it for
	CHECK(!own.Say(true, 90.0f, start));
	CHECK(!own.Say(true, 95.0f, start + 400ms));
	CHECK(!own.Say(true, CITY, start + 800ms));
	CHECK(!own.Say(true, CITY, start + 1200ms));
	const auto on = own.Say(true, CITY, start + 1300ms);
	REQUIRE(on);
	CHECK((*on == RadioState{ .kind = RadioState::kPipBoy, .flags = RadioState::kOn, .frequency = CITY }));
	CHECK(Protocol::DecodeRadioState(Protocol::Encode(*on, Protocol::MessageType::kReportRadio)) == on);
	CHECK(!own.Say(true, CITY, start + 60s));
	const auto off = own.Say(false, CITY, start + 61s);
	REQUIRE(off);
	CHECK((*off == RadioState{ .kind = RadioState::kPipBoy }));
	CHECK(!own.Say(false, CITY, start + 62s));
}

TEST("friend radio: the server tells the others each change once, a joiner who is on, and that one who left is off")
{
	RadioBook::PipBoys pipBoys;
	const RadioState   city{ .kind = RadioState::kPipBoy, .flags = RadioState::kOn, .frequency = CITY };
	CHECK(!pipBoys.Report(2, { .kind = RadioState::kPipBoy }));
	// Who it is comes from the connection, never from the message.
	auto forged = city;
	forged.playerId = 9;
	const auto told = pipBoys.Report(2, forged);
	REQUIRE(told);
	CHECK((*told == RadioState{ .playerId = 2, .kind = RadioState::kPipBoy, .flags = RadioState::kOn, .frequency = CITY }));
	CHECK(!pipBoys.Report(2, city));
	CHECK(pipBoys.Report(3, city));
	CHECK(pipBoys.All().size() == 2u);
	const auto left = pipBoys.Left(2);
	REQUIRE(left);
	CHECK((*left == RadioState{ .playerId = 2, .kind = RadioState::kPipBoy }));
	CHECK(!pipBoys.Left(2));
	REQUIRE(pipBoys.All().size() == 1u);
	CHECK(pipBoys.All()[0].playerId == 3u);
}
