// The same song and the same DJ's line at the same moment for everyone on a radio station (common/RadioRules.h): which stations
// are held, where an item told a while ago is now, what a follower does about it, when a station has gone round, and who leads.
#include "Test.h"

#include "RadioRules.h"

#include <chrono>
#include <optional>

namespace
{
	using namespace std::chrono_literals;
	using RadioRules::Do;
	using RadioRules::Item;
	using RadioRules::Kind;

	constexpr RadioRules::Action SONG{ .running = true, .sound = true, .transmitter = true, .seconds = 150.0f };
	constexpr std::uint32_t      HOST = 1, ANN = 2, BEN = 3;

	Item Song(std::uint32_t a_sound, std::uint32_t a_ms, std::uint32_t a_length = 180000, std::uint8_t a_count = 0)
	{
		return { .kind = Kind::kSong, .form = a_sound, .count = a_count, .positionMs = a_ms, .durationMs = a_length };
	}

	Item Line(std::uint32_t a_info, std::uint8_t a_response, std::uint32_t a_ms, std::uint32_t a_length = 20000)
	{
		return { .kind = Kind::kLine, .form = a_info, .response = a_response, .positionMs = a_ms, .durationMs = a_length };
	}

	Do Follow(const std::optional<Item>& a_leaders, const std::optional<Item>& a_ours, bool a_maySeek = true, RadioRules::Clock::duration a_waited = 0s)
	{
		return RadioRules::Judge(a_leaders, a_ours, a_maySeek, a_waited);
	}
}

TEST("radio rules: a song is a long sound of its own that a transmitter's action plays")
{
	CHECK(RadioRules::IsSong(SONG));
	auto line = SONG;
	line.topic = true;
	CHECK(!RadioRules::IsSong(line));
	auto announcer = SONG;
	announcer.lineBySubtype = true;
	CHECK(!RadioRules::IsSong(announcer));
	auto silent = SONG;
	silent.sound = false;
	CHECK(!RadioRules::IsSong(silent));
	auto over = SONG;
	over.running = false;
	CHECK(!RadioRules::IsSong(over));
	auto holotape = SONG;
	holotape.transmitter = false;
	CHECK(!RadioRules::IsSong(holotape));
}

TEST("radio rules: a signal's beep is no song, nor is a sound whose length is not known yet")
{
	auto action = SONG;
	action.seconds = 4.0f;
	CHECK(!RadioRules::IsSong(action));
	action.seconds = 29.9f;
	CHECK(!RadioRules::IsSong(action));
	action.seconds = 30.0f;
	CHECK(RadioRules::IsSong(action));
	action.seconds = 0.0f;
	CHECK(!RadioRules::IsSong(action));
	action.seconds = -1.0f;  // the engine's own "not known"
	CHECK(!RadioRules::IsSong(action));
}

TEST("radio rules: a station with songs or with much to say is a broadcast, a signal or a job's station is not")
{
	CHECK(RadioRules::IsBroadcast({ .songs = 45, .lines = 1089 }));
	CHECK(RadioRules::IsBroadcast({ .songs = 3 }));
	CHECK(RadioRules::IsBroadcast({ .lines = 20 }));
	CHECK(!RadioRules::IsBroadcast({ .songs = 2, .lines = 19 }));
	CHECK(!RadioRules::IsBroadcast({}));
	CHECK(!RadioRules::IsBroadcast({ .objectives = true, .songs = 45, .lines = 1089 }));
}

TEST("radio rules: a line by dialogue subtype is other quests', a topic of the station's own quest on the action or not")
{
	constexpr std::uint32_t OWN = 0x67FF9;
	CHECK(RadioRules::SaysOthers(true, OWN, OWN));  // both, as Radio Freedom's announcer
	CHECK(RadioRules::SaysOthers(true, 0, OWN));
	CHECK(RadioRules::SaysOthers(false, 0x1234, OWN));
	CHECK(!RadioRules::SaysOthers(false, OWN, OWN));
	CHECK(!RadioRules::SaysOthers(false, 0, OWN));  // a song
}

TEST("radio rules: a station that says other quests' lines is shared only by a game whose jobs are, any other broadcast always")
{
	const RadioRules::Repertoire songs{ .songs = 45, .lines = 1089 };
	const RadioRules::Repertoire jobs{ .songs = 11, .lines = 47, .others = true };
	const RadioRules::Repertoire signal{ .lines = 3 };
	CHECK(RadioRules::GoesAlong(songs, {}));
	CHECK(RadioRules::GoesAlong(jobs, {}));
	for (const RadioRules::Sharing without : { RadioRules::Sharing{ .quests = false }, RadioRules::Sharing{ .radiants = false }, RadioRules::Sharing{ .story = false } }) {
		CHECK(RadioRules::GoesAlong(songs, without));
		CHECK(!RadioRules::GoesAlong(jobs, without));
	}
	CHECK(!RadioRules::GoesAlong(signal, {}));
}

TEST("radio rules: an item told a while ago is further on by that while")
{
	const auto now = RadioRules::Now(Song(7, 60000), 2500ms);
	REQUIRE(now);
	CHECK(*now == Song(7, 62500));
	const auto back = RadioRules::Now(Line(7, 1, 4000), -5s);  // a clock that seems to have gone back moves nothing
	REQUIRE(back);
	CHECK(*back == Line(7, 1, 4000));
	auto paused = Song(7, 60000);
	paused.paused = true;
	const auto still = RadioRules::Now(paused, 1h);
	REQUIRE(still);
	CHECK(still->positionMs == 60000);
}

TEST("radio rules: an item told so long ago that it has ended is none, and so is nothing told")
{
	CHECK(RadioRules::Now(Song(7, 170000), 9999ms));
	CHECK(!RadioRules::Now(Song(7, 170000), 10s));
	CHECK(!RadioRules::Now(Item{}, 0s));
	// Its length not known, it goes on, but not past what a position can hold.
	const auto endless = RadioRules::Now(Song(7, 170000, 0), 1h);
	REQUIRE(endless);
	CHECK(endless->positionMs == 3770000);
	CHECK(!RadioRules::Now(Song(7, 170000, 0), 24h * 365));
}

TEST("radio rules: the same song is moved from two seconds apart on, either way, and not in its last five")
{
	CHECK(Follow(Song(7, 60000), Song(7, 60000)) == Do::kNothing);
	CHECK(Follow(Song(7, 61999), Song(7, 60000)) == Do::kNothing);
	CHECK(Follow(Song(7, 62000), Song(7, 60000)) == Do::kSeek);
	CHECK(Follow(Song(7, 60000), Song(7, 61999)) == Do::kNothing);
	CHECK(Follow(Song(7, 60000), Song(7, 62000)) == Do::kSeek);
	CHECK(Follow(Song(7, 175000), Song(7, 100000)) == Do::kSeek);
	CHECK(Follow(Song(7, 175001), Song(7, 100000)) == Do::kNothing);
}

TEST("radio rules: a song is moved once, and once more after our game was held up")
{
	RadioRules::Seeks seeks;
	CHECK(seeks.May());
	seeks.Used();
	CHECK(!seeks.May());
	CHECK(Follow(Song(7, 90000), Song(7, 60000), seeks.May()) == Do::kNothing);
	seeks.GameHeld();
	CHECK(seeks.May());
	seeks.GameHeld();  // two menus one after the other allow one, not two
	seeks.Used();
	CHECK(!seeks.May());
	seeks.NewItem();
	CHECK(seeks.May());
}

TEST("radio rules: a line is not moved while it speaks")
{
	CHECK(Follow(Line(7, 1, 12000), Line(7, 1, 2000)) == Do::kNothing);
}

TEST("radio rules: the leader's next item is played at once, whatever it is and whether or not anything of ours plays")
{
	CHECK(Follow(Song(7, 0), std::nullopt) == Do::kPlay);
	CHECK(Follow(Line(7, 1, 0), std::nullopt) == Do::kPlay);
	CHECK(Follow(Song(7, 60000), Song(9, 60000)) == Do::kPlay);
	CHECK(Follow(Song(7, 60000), Song(9, 60000), false) == Do::kPlay);  // not a seek
	CHECK(Follow(Line(7, 1, 0), Song(9, 60000)) == Do::kPlay);
	CHECK(Follow(Song(7, 0, 180000, 2), Song(7, 179000, 180000, 1)) == Do::kPlay);  // the same song again
	CHECK(Follow(Song(7, 0, 0), std::nullopt) == Do::kPlay);                        // its length not known yet
}

TEST("radio rules: a line of ours may finish, for three seconds, before the next item")
{
	CHECK(Follow(Line(7, 2, 0), Line(7, 1, 19000)) == Do::kNothing);
	CHECK(Follow(Line(7, 2, 2999), Line(7, 1, 21999), true, 2999ms) == Do::kNothing);
	CHECK(Follow(Line(7, 2, 3000), Line(7, 1, 22000), true, 3s) == Do::kPlay);
	CHECK(Follow(Song(7, 0), Line(7, 1, 19000)) == Do::kNothing);  // the same number, but a song
	CHECK(Follow(Song(7, 0), Line(7, 0, 19000), true, 3s) == Do::kPlay);
}

TEST("radio rules: an item come upon near its end is left for the next, a short one just begun is played")
{
	CHECK(Follow(Song(7, 175000), std::nullopt) == Do::kPlay);
	CHECK(Follow(Song(7, 175001), std::nullopt) == Do::kNothing);
	CHECK(Follow(Line(7, 1, 18000), std::nullopt) == Do::kPlay);
	CHECK(Follow(Line(7, 1, 18001), std::nullopt) == Do::kNothing);
	CHECK(Follow(Line(7, 1, 300, 1500), std::nullopt) == Do::kPlay);
}

TEST("radio rules: nothing is done while the leader plays nothing or either game is paused")
{
	CHECK(Follow(std::nullopt, Song(7, 60000)) == Do::kNothing);
	CHECK(Follow(Item{}, Song(7, 60000)) == Do::kNothing);
	auto paused = Song(7, 60000);
	paused.paused = true;
	CHECK(Follow(paused, Song(7, 100000)) == Do::kNothing);
	CHECK(Follow(paused, std::nullopt) == Do::kNothing);
	CHECK(Follow(Song(7, 100000), paused) == Do::kNothing);
	CHECK(Follow(Song(9, 100000), paused) == Do::kNothing);
}

TEST("radio rules: an item begins from its start, from the leader's place, or as far into a recording of another length")
{
	CHECK(RadioRules::StartMs(Song(7, 1000), 180000) == 0);
	CHECK(RadioRules::StartMs(Song(7, 1001), 180000) == 1001);
	CHECK(RadioRules::StartMs(Line(7, 1, 10000), 21000) == 10000);  // 5 % longer
	CHECK(RadioRules::StartMs(Line(7, 1, 10000), 30000) == 15000);
	CHECK(RadioRules::StartMs(Line(7, 1, 10000), 10000) == 5000);
	CHECK(RadioRules::StartMs(Line(7, 1, 19900), 19500) == 19500);  // never past our own end
	CHECK(RadioRules::StartMs(Line(7, 1, 10000), 0) == 10000);
	CHECK(RadioRules::StartMs(Line(7, 1, 10000, 0), 30000) == 10000);
}

TEST("radio rules: a scene goes round when it starts at a phase no later than its last")
{
	RadioRules::Round round;
	CHECK(!round.Starts(10, 5));
	CHECK(!round.Starts(10, 6));
	CHECK(!round.Starts(10, 44));  // the closing line belongs to the round
	CHECK(round.Starts(10, 0));
	CHECK(!round.Starts(10, 1));
	CHECK(round.Starts(10, 1));  // a scene of one phase, again
}

TEST("radio rules: a loop with a scene for each song goes round when it comes back to a scene that played")
{
	RadioRules::Round round;
	CHECK(!round.Starts(10, 4));
	CHECK(!round.Starts(21, 0));
	CHECK(round.Starts(10, 4));
	CHECK(!round.Starts(21, 0));  // the same song in the next round
	CHECK(round.Starts(10, 0));
	CHECK(!round.Starts(10, 4));
}

TEST("radio rules: a station let go is skipped to its next round, another scene, or three seconds on")
{
	CHECK(!RadioRules::SkipEnds(10, 3, 10, 4, 0s));
	CHECK(!RadioRules::SkipEnds(10, 3, 10, 44, 2999ms));
	CHECK(RadioRules::SkipEnds(10, 3, 10, 0, 0s));
	CHECK(RadioRules::SkipEnds(10, 3, 10, 3, 0s));
	CHECK(RadioRules::SkipEnds(10, 3, 21, 4, 0s));
	CHECK(RadioRules::SkipEnds(10, 3, 10, 44, 3s));
}

TEST("radio rules: a station is unheard after two seconds, not when its signal flickers")
{
	CHECK(!RadioRules::Unheard(0s));
	CHECK(!RadioRules::Unheard(1999ms));
	CHECK(RadioRules::Unheard(2s));
}

TEST("radio rules: a held line that opens the round is played, a later one or a song is not")
{
	CHECK(RadioRules::OpensRound(true, 0, 0));
	CHECK(!RadioRules::OpensRound(true, 43, 0));
	CHECK(!RadioRules::OpensRound(false, 0, 0));  // a scene of one song
}

TEST("radio rules: with the host not listening, whoever has listened longest leads")
{
	const auto       now = RadioRules::Clock::now();
	RadioRules::Lead lead;
	CHECK(!lead.Leader());
	lead.Listens(BEN, false, now);
	lead.Listens(ANN, false, now);
	CHECK(lead.Leader() == BEN);  // not the lowest number
	lead.Listens(BEN, false, now);  // said again
	lead.Stopped(BEN);
	CHECK(lead.Leader() == ANN);
	lead.Listens(BEN, false, now);
	CHECK(lead.Leader() == ANN);
	lead.Stopped(ANN);
	lead.Stopped(BEN);
	CHECK(!lead.Leader());
	CHECK(lead.Empty());
}

TEST("radio rules: a host who tunes in gets the lead when the station goes round, not before")
{
	const auto       now = RadioRules::Clock::now();
	RadioRules::Lead lead;
	lead.Listens(ANN, false, now);
	CHECK(!lead.Wished());
	lead.Listens(HOST, true, now);
	lead.Tick(now, now);
	CHECK(lead.Leader() == ANN);
	CHECK(lead.Wished());
	CHECK(!RadioRules::MayYield(false, 1min));
	CHECK(RadioRules::MayYield(true, 1min));
	lead.Yielded();
	CHECK(lead.Leader() == HOST);
	CHECK(!lead.Wished());
}

TEST("radio rules: a leader asked to yield waits ten minutes at most for a station that never goes round")
{
	CHECK(!RadioRules::MayYield(false, 599s));
	CHECK(RadioRules::MayYield(false, 10min));
}

TEST("radio rules: nobody but the host is yielded to, nor a host whose game is paused")
{
	const auto       now = RadioRules::Clock::now();
	RadioRules::Lead lead;
	lead.Listens(ANN, false, now);
	lead.Listens(BEN, false, now);
	CHECK(!lead.Wished());
	lead.Yielded();
	CHECK(lead.Leader() == ANN);
	lead.Listens(HOST, true, now);
	lead.Paused(HOST, true, now);
	CHECK(!lead.Wished());
	lead.Yielded();
	CHECK(lead.Leader() == ANN);
}

TEST("radio rules: when the leader stops, a listening host comes before those who listened longer")
{
	const auto       now = RadioRules::Clock::now();
	RadioRules::Lead lead;
	lead.Listens(ANN, false, now);
	lead.Listens(BEN, false, now);
	lead.Listens(HOST, true, now);
	lead.Stopped(ANN);
	CHECK(lead.Leader() == HOST);
	lead.Stopped(HOST);
	CHECK(lead.Leader() == BEN);
}

TEST("radio rules: a paused leader leads until three seconds after their item ran out, and does not take the lead back")
{
	const auto       start = RadioRules::Clock::now();
	RadioRules::Lead lead;
	lead.Listens(ANN, false, start);
	lead.Listens(BEN, false, start);
	lead.Paused(ANN, true, start);
	lead.Tick(start + 60s, start + 60s);
	CHECK(lead.Leader() == ANN);
	lead.Tick(start + 62999ms, start + 60s);
	CHECK(lead.Leader() == ANN);
	lead.Tick(start + 63s, start + 60s);
	CHECK(lead.Leader() == BEN);
	lead.Paused(ANN, false, start + 64s);
	lead.Tick(start + 65s, start + 60s);
	CHECK(lead.Leader() == BEN);
}

TEST("radio rules: a leader paused between two items leads three seconds more")
{
	const auto       start = RadioRules::Clock::now();
	RadioRules::Lead lead;
	lead.Listens(ANN, false, start);
	lead.Listens(BEN, false, start);
	lead.Paused(ANN, true, start);
	lead.Paused(ANN, true, start + 2s);  // said again: still paused since the start
	lead.Tick(start + 2999ms, start - 1min);
	CHECK(lead.Leader() == ANN);
	lead.Tick(start + 3s, start - 1min);
	CHECK(lead.Leader() == BEN);
}

TEST("radio rules: with everybody paused nobody leads, and the first to go on does")
{
	const auto       start = RadioRules::Clock::now();
	RadioRules::Lead lead;
	lead.Listens(ANN, false, start);
	lead.Listens(BEN, false, start);
	lead.Paused(ANN, true, start);
	lead.Paused(BEN, true, start);
	lead.Tick(start + 3s, start);
	CHECK(!lead.Leader());
	lead.Paused(BEN, false, start + 4s);
	CHECK(lead.Leader() == BEN);
}

TEST("radio rules: the leader has jumped when their place is two seconds or more from where it would be, or they go on after a pause")
{
	const RadioRules::Item before{ .kind = RadioRules::Kind::kSong, .form = 1, .count = 3, .positionMs = 60000, .durationMs = 200000 };
	const auto             told = [&](std::uint32_t a_position) {
		auto now = before;
		now.positionMs = a_position;
		return now;
	};
	const auto since = std::chrono::seconds(10);
	CHECK(!RadioRules::Jumped(before, told(70000), since));
	CHECK(!RadioRules::Jumped(before, told(68100), since));
	CHECK(!RadioRules::Jumped(before, told(71900), since));
	CHECK(RadioRules::Jumped(before, told(68000), since));
	CHECK(RadioRules::Jumped(before, told(72000), since));
	CHECK(RadioRules::Jumped(before, told(30000), since));
	auto next = told(0);
	next.count = 4;
	CHECK(!RadioRules::Jumped(before, next, since));  // another item is begun, not moved to
	auto paused = before;
	paused.paused = true;
	CHECK(!RadioRules::Jumped(paused, paused, since));
	CHECK(RadioRules::Jumped(paused, before, since));
}
