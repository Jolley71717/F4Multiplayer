// The holotape a friend plays, heard from their stand-in (src/game/FriendTape.h), and the server's table of them (RadioBook::Tapes).

#include "Test.h"

#include "RadioBook.h"
#include "game/FriendTape.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using FriendTape::Clock;
	using FriendTape::StandIn;
	using Protocol::RadioState;

	constexpr std::uint32_t TAPE = 0x0001F1A2;  // its scene
	constexpr auto          T0 = Clock::time_point{} + 1h;

	RadioState Line(std::uint8_t a_response, std::uint32_t a_position = 0, std::uint32_t a_duration = 8000)
	{
		return { .source = TAPE, .info = 0x000333AA, .response = a_response, .voiceType = 0x000444BB, .positionMs = a_position, .durationMs = a_duration };
	}

	RadioState Word(std::uint32_t a_player, std::uint8_t a_item, RadioState a_what)
	{
		a_what.playerId = a_player;
		a_what.kind = RadioState::kTape;
		a_what.flags = RadioState::kOn;
		a_what.item = a_item;
		return a_what;
	}

	// The game's sounds. Taking away what isn't there, or beginning over what is, is a fault.
	struct Game
	{
		struct Sound
		{
			std::uint32_t handle = 0;
			std::uint8_t  response = 0;
			float         volume = 0.0f;
			std::uint32_t at = 0;
		};
		std::map<std::uint32_t, Sound> sounds;
		bool                           lacks = false;
		bool                           silent = false;  // begun, and not yet seen playing
		int                            starts = 0, seeks = 0;

		bool Start(std::uint32_t a_player, std::uint32_t a_handle, const RadioState& a_what, float a_volume)
		{
			++starts;
			CHECK(!sounds.contains(a_player));
			if (!lacks) {
				sounds[a_player] = { a_handle, a_what.response, a_volume, 0 };
			}
			return !lacks;
		}
		bool IsPlaying(std::uint32_t a_player) { return !silent && sounds.contains(a_player); }
		void Seek(std::uint32_t a_player, std::uint32_t a_ms)
		{
			++seeks;
			REQUIRE(sounds.contains(a_player));
			sounds[a_player].at = a_ms;
		}
		void SetVolume(std::uint32_t a_player, float a_volume)
		{
			REQUIRE(sounds.contains(a_player));
			sounds[a_player].volume = a_volume;
		}
		void Stop(std::uint32_t a_player) { CHECK(sounds.erase(a_player) == 1u); }
	};

	const std::vector<StandIn> NEAR = { { 2, 20, 100.0f } };
}

TEST("friend tape: our own is told as each line begins, once more with its length, every ten seconds, and as it stops")
{
	FriendTape::Own own;
	CHECK(!own.Say(std::nullopt, T0));  // no tape: what the others take it for
	const auto first = own.Say(Line(1, 0, 0), T0);
	REQUIRE(first);
	CHECK(first->kind == RadioState::kTape);
	CHECK(first->flags == RadioState::kOn);
	CHECK(Protocol::RadioStateOk(*first));
	CHECK(!own.Say(Line(1, 50, 0), T0 + 100ms));
	const auto measured = own.Say(Line(1, 200, 30000), T0 + 200ms);
	REQUIRE(measured);
	CHECK(measured->item == first->item);
	CHECK(measured->durationMs == 30000u);
	CHECK(!own.Say(Line(1, 5000, 30000), T0 + 5s));
	const auto again = own.Say(Line(1, 10300, 30000), T0 + 10300ms);
	REQUIRE(again);
	CHECK(again->item == first->item);
	CHECK(again->positionMs == 10300u);
	CHECK(!own.Say(RadioState{ .source = TAPE }, T0 + 30s));  // between two lines
	const auto second = own.Say(Line(2), T0 + 31s);
	REQUIRE(second);
	CHECK(second->item != first->item);
	const auto off = own.Say(std::nullopt, T0 + 32s);  // paused
	REQUIRE(off);
	CHECK(off->flags == 0);
	CHECK(Protocol::RadioStateOk(*off));
	CHECK(!own.Say(std::nullopt, T0 + 33s));
	const auto resumed = own.Say(Line(2), T0 + 40s);  // the line begins anew
	REQUIRE(resumed);
	CHECK(resumed->item != second->item);
}

TEST("friend tape: the same line begun anew is another item, a place that wobbles isn't")
{
	FriendTape::Own own;
	const auto      first = own.Say(Line(1, 5000), T0);
	REQUIRE(first);
	CHECK(!own.Say(Line(1, 4900), T0 + 100ms));
	CHECK(!own.Say(Line(1, 6000), T0 + 1200ms));
	const auto anew = own.Say(Line(1, 100), T0 + 1300ms);
	REQUIRE(anew);
	CHECK(anew->item != first->item);
}

TEST("friend tape: a line sounds at the stand-in from its start, the next takes its place, and it ends as the tape does")
{
	Game              game;
	FriendTape::Tapes tapes;
	tapes.OnWord(Word(2, 1, Line(1)), T0);
	tapes.Frame(game, {}, 0.5f, false, T0);  // no stand-in yet
	CHECK(game.sounds.empty());
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 100ms);
	REQUIRE(game.sounds.contains(2));
	CHECK(game.sounds[2].handle == 20u);
	CHECK(game.sounds[2].volume == 0.5f);
	CHECK(game.seeks == 0);  // near enough to its start
	tapes.OnWord(Word(2, 1, Line(1, 4000)), T0 + 4s);  // told again
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 4s);
	CHECK(game.starts == 1);
	CHECK(game.seeks == 0);
	tapes.OnWord(Word(2, 2, Line(2)), T0 + 8s);
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 8s);
	CHECK(game.starts == 2);
	CHECK(game.sounds[2].response == 2);
	tapes.OnWord({ .playerId = 2, .kind = RadioState::kTape }, T0 + 9s);
	CHECK(game.sounds.size() == 1u);  // a word alone touches nothing of the game
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 9s);
	CHECK(game.sounds.empty());
	CHECK(tapes.Known() == 0u);
	// Paused and on again within one look: the line begins anew here as well.
	tapes.OnWord(Word(2, 3, Line(2)), T0 + 10s);
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 10s);
	tapes.OnWord({ .playerId = 2, .kind = RadioState::kTape }, T0 + 11s);
	tapes.OnWord(Word(2, 4, Line(2)), T0 + 11s);
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 11s);
	CHECK(game.starts == 4);
	CHECK(game.sounds.size() == 1u);
}

TEST("friend tape: come upon partway it is moved to its place once it plays, and one that is over isn't begun")
{
	Game              game;
	FriendTape::Tapes tapes;
	tapes.OnWord(Word(2, 1, Line(1, 2000)), T0);
	tapes.Frame(game, { { 2, 20, 9000.0f } }, 0.5f, false, T0);  // too far off
	CHECK(game.starts == 0);
	game.silent = true;
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 1s);
	CHECK(game.seeks == 0);  // it has no place yet
	game.silent = false;
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 1500ms);
	CHECK(game.sounds[2].at == 3500u);
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 1600ms);
	CHECK(game.seeks == 1);
	Game              later;
	FriendTape::Tapes late;
	late.OnWord(Word(2, 1, Line(1, 2000)), T0);
	late.Frame(later, NEAR, 0.5f, false, T0 + 6s);
	CHECK(later.starts == 0);
}

TEST("friend tape: a recording this game lacks is tried once and silent, the next one plays")
{
	Game              game;
	FriendTape::Tapes tapes;
	game.lacks = true;
	tapes.OnWord(Word(2, 1, Line(1)), T0);
	tapes.Frame(game, NEAR, 0.5f, false, T0);
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 1s);
	CHECK(game.starts == 1);
	game.lacks = false;
	tapes.OnWord(Word(2, 2, Line(2)), T0 + 2s);
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 2s);
	CHECK(game.sounds.size() == 1u);
}

TEST("friend tape: a sound that never ends by itself is ended a second after its recording should be over, one of unknown length after a minute")
{
	for (const std::uint32_t length : { 8000u, 0u }) {
		Game              game;
		FriendTape::Tapes tapes;
		const auto        end = length != 0 ? 9s : 60s;
		tapes.OnWord(Word(2, 1, Line(1, 0, length)), T0);
		tapes.Frame(game, NEAR, 0.5f, false, T0);
		tapes.Frame(game, NEAR, 0.5f, false, T0 + end - 100ms);
		CHECK(game.sounds.size() == 1u);
		tapes.Frame(game, NEAR, 0.5f, false, T0 + end);
		CHECK(game.sounds.empty());
		tapes.Frame(game, NEAR, 0.5f, false, T0 + end + 1s);
		CHECK(game.starts == 1);
	}
}

TEST("friend tape: at half its volume while our own plays, silent at volume 0, and back where it is by then")
{
	Game              game;
	FriendTape::Tapes tapes;
	tapes.OnWord(Word(2, 1, Line(1)), T0);
	tapes.Frame(game, NEAR, 0.5f, false, T0);
	tapes.Frame(game, NEAR, 0.5f, true, T0 + 1s);
	CHECK(game.sounds[2].volume == 0.25f);
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 2s);
	CHECK(game.sounds[2].volume == 0.5f);
	CHECK(game.starts == 1);
	tapes.Frame(game, NEAR, 0.0f, false, T0 + 3s);
	CHECK(game.sounds.empty());
	tapes.Frame(game, NEAR, 1.0f, false, T0 + 4s);
	REQUIRE(game.sounds.size() == 1u);
	CHECK(game.sounds[2].at == 4000u);
}

TEST("friend tape: a stand-in about to be deleted loses its sound first, and the next one goes on with it, as after a load")
{
	Game              game;
	FriendTape::Tapes tapes;
	tapes.OnWord(Word(2, 1, Line(1)), T0);
	tapes.OnWord(Word(3, 1, Line(1)), T0);
	tapes.Frame(game, { { 2, 20, 100.0f }, { 3, 30, 100.0f } }, 0.5f, false, T0);
	tapes.BeforeDelete(game, 20);
	tapes.BeforeDelete(game, 0);
	CHECK(!game.sounds.contains(2));
	CHECK(game.sounds.contains(3));
	tapes.Frame(game, { { 2, 21, 100.0f }, { 3, 30, 100.0f } }, 0.5f, false, T0 + 2s);
	CHECK(game.sounds[2].handle == 21u);
	CHECK(game.sounds[2].at == 2000u);
	tapes.Clear(game);
	CHECK(game.sounds.empty());
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 5s);
	CHECK(game.sounds.size() == 1u);
	tapes.Clear(game);
	tapes.Forget();
	tapes.Frame(game, NEAR, 0.5f, false, T0 + 5s);
	CHECK(game.sounds.empty());
}

TEST("friend tape: three sound at once, a fourth as one of them ends")
{
	Game                 game;
	FriendTape::Tapes    tapes;
	std::vector<StandIn> standIns;
	for (std::uint32_t player = 2; player <= 5; ++player) {
		tapes.OnWord(Word(player, 1, Line(1)), T0);
		standIns.push_back({ player, player * 10, 100.0f });
	}
	tapes.Frame(game, standIns, 0.5f, false, T0);
	CHECK(game.sounds.size() == 3u);
	CHECK(!game.sounds.contains(5));
	tapes.OnWord({ .playerId = 2, .kind = RadioState::kTape }, T0 + 1s);
	tapes.Frame(game, standIns, 0.5f, false, T0 + 1s);
	CHECK(game.sounds.contains(5));
}

TEST("friend tape: the server passes each word on under its player's name, and tells a joiner where the line is by now")
{
	RadioBook::Tapes book;
	CHECK(!book.Report(2, { .kind = RadioState::kTape }, T0));
	const auto told = book.Report(2, Word(77, 1, Line(1, 1000)), T0);
	REQUIRE(told);
	CHECK(told->playerId == 2u);
	const auto all = book.All(T0 + 2s);
	REQUIRE(all.size() == 1u);
	CHECK(all[0].positionMs == 3000u);
	CHECK(Protocol::RadioStateOk(all[0]));
	CHECK(book.All(T0 + 7s).empty());  // over: the next is told as it begins
	const auto left = book.Left(2);
	REQUIRE(left);
	CHECK((*left == RadioState{ .playerId = 2, .kind = RadioState::kTape }));
	CHECK(!book.Left(2));
	CHECK(book.All(T0).empty());
}
