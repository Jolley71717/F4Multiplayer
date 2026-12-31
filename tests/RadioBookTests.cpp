// Who leads a radio station and what plays on it: the wire (kReportRadio, kRadio), the server's table (common/RadioBook.h), and a
// real server.

#include "ServerFixture.h"

#include "RadioBook.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;
using Protocol::RadioState;

namespace
{
	constexpr std::uint32_t CITY = 0x0001F00D;  // stations
	constexpr std::uint32_t CLASSICAL = 0x0001F00E;
	constexpr std::uint32_t SONG = 0x0002A001;
	constexpr std::uint32_t LINE = 0x0002B001;
	constexpr std::uint32_t VOICE = 0x0002C001;
	constexpr std::uint32_t HOST = 1, ANN = 2, BEN = 3;

	const auto T0 = RadioBook::Clock::time_point{} + 1h;

	RadioState Listens(std::uint32_t a_station = CITY) { return { .flags = RadioState::kOn, .source = a_station }; }

	RadioState Song(std::uint16_t a_sequence, std::uint8_t a_item, std::uint32_t a_position = 0, std::uint32_t a_duration = 180000)
	{
		return { .flags = RadioState::kOn, .sequence = a_sequence, .item = a_item, .source = CITY, .sound = SONG, .positionMs = a_position, .durationMs = a_duration };
	}

	RadioState With(RadioState a_state, int a_flags)
	{
		a_state.flags = static_cast<std::uint8_t>(a_state.flags | a_flags);
		return a_state;
	}

	struct Table
	{
		RadioBook::Book              book;
		std::vector<RadioBook::Word> words;

		std::vector<RadioBook::Word> Says(std::uint32_t a_player, const RadioState& a_state, RadioBook::Clock::time_point a_now = T0)
		{
			words.clear();
			CHECK(book.Report(a_player, a_player == HOST, a_state, a_now, words));
			return words;
		}

		std::vector<RadioBook::Word> Tick(RadioBook::Clock::time_point a_now)
		{
			words.clear();
			book.Tick(a_now, words);
			return words;
		}

		std::vector<RadioBook::Word> Left(std::uint32_t a_player)
		{
			words.clear();
			book.Left(a_player, words);
			return words;
		}

		[[nodiscard]] RadioState For(std::uint32_t a_player, RadioBook::Clock::time_point a_now = T0) const { return book.For(CITY, a_player, a_now); }
	};

	using Words = std::vector<RadioBook::Word>;
	const Words TO_ALL{ { .station = CITY } };
}

TEST("radio message: only what a game can say is read")
{
	const auto reads = [](const RadioState& a_state) { return Protocol::DecodeRadioState(Protocol::Encode(a_state, MT::kReportRadio)) == a_state; };
	const RadioState line{ .flags = RadioState::kOn, .source = CITY, .info = LINE, .response = 1, .voiceType = VOICE, .positionMs = 10 };
	CHECK(reads(Song(3, 4, 180000)));
	CHECK(reads(Song(3, 4, Protocol::MAX_RADIO_MS, 0)));
	CHECK(reads(line));
	CHECK(reads(Listens()));
	CHECK(reads(With(Listens(), 31)));
	CHECK(reads({ .kind = RadioState::kPipBoy, .flags = 1, .frequency = 1000.0f }));
	CHECK(reads({ .kind = RadioState::kTape, .flags = 1, .source = CITY, .sound = SONG }));
	CHECK(reads({ .kind = RadioState::kTape }));

	const auto but = [](RadioState a_state, auto a_change) {
		a_change(a_state);
		return a_state;
	};
	const RadioState pipBoy{ .kind = RadioState::kPipBoy, .flags = 1, .frequency = 98.0f };
	const RadioState bad[] = {
		but(line, [](RadioState& s) { s.sound = SONG; }),
		but(line, [](RadioState& s) { s.response = 0; }),
		but(line, [](RadioState& s) { s.voiceType = 0; }),
		but(line, [](RadioState& s) { s.info = 0; }),
		but(line, [](RadioState& s) { s.info = 0xFF000801; }),
		but(line, [](RadioState& s) { s.voiceType = 0xFF000801; }),
		but(Song(1, 1), [](RadioState& s) { s.sound = 0xFF000801; }),
		but(Song(1, 1), [](RadioState& s) { s.source = 0xFF000801; }),
		but(Song(1, 1), [](RadioState& s) { s.source = 0; }),
		but(Song(1, 1), [](RadioState& s) { s.response = 1; }),
		but(Song(1, 1), [](RadioState& s) { s.frequency = 98.0f; }),
		but(Song(1, 1), [](RadioState& s) { s.flags = 32; }),
		but(Song(1, 1), [](RadioState& s) { s.kind = 3; }),
		Song(1, 1, 180001),
		Song(1, 1, Protocol::MAX_RADIO_MS + 1, 0),
		Song(1, 1, 0, Protocol::MAX_RADIO_MS + 1),
		but(Listens(), [](RadioState& s) { s.positionMs = 1; }),
		but(Listens(), [](RadioState& s) { s.durationMs = 1; }),
		but(pipBoy, [](RadioState& s) { s.frequency = 1000.5f; }),
		but(pipBoy, [](RadioState& s) { s.frequency = -1.0f; }),
		but(pipBoy, [](RadioState& s) { s.frequency = std::nanf(""); }),
		but(pipBoy, [](RadioState& s) { s.source = CITY; }),
		but(pipBoy, [](RadioState& s) { s.sound = SONG; }),
		{ .kind = RadioState::kTape, .flags = 1 },
		{ .kind = RadioState::kTape, .source = CITY, .frequency = 1.0f },
	};
	for (const auto& state : bad) {
		CHECK(!Protocol::DecodeRadioState(Protocol::Encode(state, MT::kReportRadio)));
	}
}

TEST("radio book: the first who listens leads, and what they play goes to the others as far as it has got")
{
	Table t;
	CHECK(t.Says(ANN, Song(0, 1, 5000)) == TO_ALL);  // led from this very report on
	CHECK((t.For(BEN) == With(RadioState{ .playerId = ANN, .sequence = 1, .item = 1, .source = CITY, .sound = SONG, .positionMs = 5000, .durationMs = 180000 }, RadioState::kOn)));
	CHECK(t.For(ANN).flags == (RadioState::kOn | RadioState::kYouLead));
	CHECK(t.For(BEN, T0 + 10s).positionMs == 15000);
	CHECK(t.For(BEN, T0 + 174999ms).sound == SONG);
	const auto over = t.For(BEN, T0 + 175s);
	CHECK(over.sound == 0);
	CHECK(over.positionMs == 0);
	CHECK(over.playerId == ANN);

	CHECK(t.Says(BEN, Listens()).empty());
	CHECK((t.Says(ANN, Song(1, 2)) == Words{ { .station = CITY, .except = ANN } }));
	CHECK(t.For(BEN).item == 2);
	CHECK(t.For(BEN).sequence == 1);
	CHECK(t.Says(ANN, Listens()).empty());  // sequence 0: from before they were told
	CHECK(t.For(BEN).item == 2);
}

TEST("radio book: an item of unknown length goes on, for half an hour at most")
{
	Table t;
	t.Says(ANN, Song(0, 1, 0, 0));
	CHECK(t.For(BEN, T0 + 29min).sound == SONG);
	CHECK(t.For(BEN, T0 + 30min).sound == 0);
}

TEST("radio book: only the leader says what plays, under the number of its lead")
{
	Table t;
	t.Says(ANN, Song(0, 1));
	CHECK(t.Says(BEN, Song(1, 9)).empty());
	CHECK(t.For(HOST).item == 1);
	CHECK(t.Says(BEN, With(Listens(), RadioState::kYielded)).empty());
	CHECK(t.Says(ANN, Listens(CLASSICAL)).size() == 1);
	CHECK(t.For(HOST).item == 1);  // another station

	// Ann stops, Ben leads: what Ann's game sent under its old number counts for nothing, even once Ann leads again.
	CHECK((t.Says(ANN, { .source = CITY }) == TO_ALL));
	CHECK(t.For(HOST).playerId == BEN);
	CHECK(t.For(HOST).sequence == 3);
	CHECK(t.For(HOST, T0 + 1s).positionMs == 1000);  // the song goes on to its end
	CHECK(t.Says(ANN, Song(1, 5)).empty());
	CHECK((t.Says(BEN, { .source = CITY }) == TO_ALL));
	CHECK(t.For(HOST).playerId == ANN);
	CHECK(t.Says(ANN, Song(1, 5)).empty());
	CHECK(t.For(HOST).item == 1);
	CHECK(t.Says(ANN, Song(4, 6)).size() == 1);
	CHECK(t.For(HOST).item == 6);
}

TEST("radio book: when the last one stops or leaves, everyone hears that nobody leads and the station is forgotten")
{
	Table t;
	t.Says(ANN, Song(0, 1));
	CHECK(t.Says(ANN, { .source = CITY }) == TO_ALL);
	CHECK((t.For(BEN) == RadioState{ .sequence = 2, .source = CITY }));
	CHECK(t.book.All().empty());
	CHECK(t.Says(ANN, { .source = CITY }).empty());

	t.Says(ANN, Song(0, 1));
	t.Says(BEN, Listens());
	t.Says(ANN, Listens(CLASSICAL));
	CHECK((t.book.All() == std::vector<std::uint32_t>{ CITY, CLASSICAL }));
	CHECK((t.Left(ANN) == Words{ { .station = CITY }, { .station = CLASSICAL } }));
	CHECK(t.For(HOST).playerId == BEN);
	CHECK((t.book.All() == std::vector<std::uint32_t>{ CITY }));
	CHECK(t.Left(HOST).empty());
}

TEST("radio book: a host who tunes in has the leader asked to yield, and leads once it did")
{
	Table t;
	t.Says(ANN, Song(0, 1));
	CHECK((t.Says(HOST, Listens()) == Words{ { .station = CITY, .only = ANN } }));
	CHECK(t.For(ANN).flags == (RadioState::kOn | RadioState::kYouLead | RadioState::kPleaseYield));
	CHECK(t.For(HOST).flags == RadioState::kOn);
	CHECK(t.Says(HOST, Listens()).empty());  // asked once
	CHECK(t.Says(ANN, With(Listens(), RadioState::kYielded)).empty());  // not under its lead's number
	CHECK(t.For(ANN).playerId == ANN);
	CHECK(t.Says(ANN, With(Song(1, 1), RadioState::kYielded)) == TO_ALL);
	CHECK((t.For(HOST) == RadioState{ .playerId = HOST, .flags = RadioState::kOn | RadioState::kYouLead, .sequence = 2, .source = CITY }));
	CHECK(t.For(ANN).flags == RadioState::kOn);
}

TEST("radio book: a leader who yields to a host gone meanwhile is told to go on")
{
	Table t;
	t.Says(ANN, Song(0, 1));
	t.Says(HOST, Listens());
	CHECK((t.Says(HOST, { .source = CITY }) == Words{ { .station = CITY, .only = ANN } }));  // not asked any more
	CHECK(t.For(ANN).flags == (RadioState::kOn | RadioState::kYouLead));
	CHECK((t.Says(ANN, With({ .flags = 1, .sequence = 1, .source = CITY }, RadioState::kYielded)) == Words{ { .station = CITY, .only = ANN } }));
	CHECK((t.For(ANN) == RadioState{ .playerId = ANN, .flags = RadioState::kOn | RadioState::kYouLead, .sequence = 1, .source = CITY }));
}

TEST("radio book: a paused leader leads until three seconds after its song ran out for the others")
{
	Table t;
	t.Says(ANN, Song(0, 1));
	t.Says(BEN, Listens());
	const auto paused = With(Song(1, 1, 170000), RadioState::kPaused);
	CHECK((t.Says(ANN, paused, T0 + 170s) == Words{ { .station = CITY, .except = ANN } }));
	CHECK(t.For(BEN, T0 + 175s).positionMs == 170000);
	CHECK((t.For(BEN, T0 + 175s).flags & RadioState::kPaused) != 0);
	CHECK(t.Says(ANN, paused, T0 + 179s).empty());  // said again: the song did not wait for it
	CHECK(t.Tick(T0 + 182999ms).empty());
	CHECK(t.Tick(T0 + 183s) == TO_ALL);
	CHECK((t.For(BEN, T0 + 183s) == RadioState{ .playerId = BEN, .flags = RadioState::kOn | RadioState::kYouLead, .sequence = 2, .source = CITY }));
	CHECK(t.Tick(T0 + 1h).empty());
}

TEST("radio book: a paused leader who leaves mid-song leaves the song playing on")
{
	Table t;
	t.Says(ANN, Song(0, 1));
	t.Says(BEN, Listens());
	t.Says(ANN, With(Song(1, 1, 60000), RadioState::kPaused), T0 + 60s);
	t.Left(ANN);
	const auto now = t.For(BEN, T0 + 70s);
	CHECK(now.positionMs == 70000);
	CHECK((now.flags & RadioState::kPaused) == 0);
}

TEST("radio book: a player alone who pauses for long leads again when they go on, with what they play")
{
	Table t;
	t.Says(ANN, Song(0, 1));
	t.Says(ANN, With(Song(1, 1, 170000), RadioState::kPaused), T0 + 170s);
	CHECK(t.Tick(T0 + 183s) == TO_ALL);
	CHECK(t.For(BEN).playerId == 0);
	CHECK(t.For(BEN).flags == 0);
	CHECK(t.Says(ANN, Song(1, 1, 170000), T0 + 20min) == TO_ALL);
	CHECK(t.For(BEN, T0 + 20min).playerId == ANN);
	CHECK(t.For(BEN, T0 + 20min).positionMs == 170000);
}

TEST("radio book: a leader who goes on after a pause is told of, and one who is paused as they begin is told as paused")
{
	Table t;
	CHECK(t.Says(ANN, With(Song(0, 1, 60000), RadioState::kPaused)) == TO_ALL);
	CHECK((t.For(BEN, T0 + 1s).flags & RadioState::kPaused) != 0);
	CHECK(t.For(BEN, T0 + 1s).positionMs == 60000);
	CHECK((t.Says(ANN, Song(1, 1, 60000), T0 + 5s) == Words{ { .station = CITY, .except = ANN } }));
	CHECK((t.For(BEN, T0 + 6s).flags & RadioState::kPaused) == 0);
	CHECK(t.For(BEN, T0 + 6s).positionMs == 61000);
}

TEST("radio book: a lead's number is never 0, however many leads there were")
{
	Table t;
	for (int i = 0; i < 0x8000; ++i) {
		t.Says(ANN, Listens());
		CHECK(t.For(ANN).sequence != 0);
		t.Says(ANN, { .source = CITY });
		CHECK(t.For(ANN).sequence != 0);
	}
}

TEST("radio book: a player listens to so many stations at most, and may still speak of those")
{
	Table t;
	for (std::uint32_t i = 0; i < Protocol::MAX_RADIO_STATIONS_PER_PLAYER; ++i) {
		CHECK(t.Says(ANN, Listens(CITY + i)).size() == 1);
	}
	const std::uint32_t more = CITY + 100;
	t.words.clear();
	CHECK(!t.book.Report(ANN, false, Listens(more), T0, t.words));
	CHECK(t.words.empty());
	CHECK(t.book.All().size() == Protocol::MAX_RADIO_STATIONS_PER_PLAYER);
	t.Says(ANN, Listens());
	CHECK(t.Says(BEN, Listens(more)).size() == 1);
	t.words.clear();
	CHECK(!t.book.Report(ANN, false, Listens(more), T0, t.words));  // nor join another's there
	t.Says(ANN, { .source = CITY });
	CHECK(t.Says(ANN, Listens(more)).empty());
}

namespace
{
	std::vector<RadioState> Told(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kRadio, [](auto a_data) { return Protocol::DecodeRadioState(a_data); });
	}

	void Say(Fixture& a_f, PeerId a_peer, const RadioState& a_state) { a_f.fake->Deliver(a_peer, Protocol::Encode(a_state, MT::kReportRadio)); }
}

TEST("server radio: the leader's song reaches the others under its name, and a joiner hears it from where it is")
{
	Fixture    f;
	const auto ann = JoinAs(f, 1, "Ann", 0x11);
	const auto ben = JoinAs(f, 2, "Ben", 0x22);
	Clear(f, { 1, 2 });
	auto song = Song(0, 1, 5000);
	song.playerId = ben;  // whoever they say they are
	Say(f, 1, song);
	const auto atBen = Told(f, 2);
	REQUIRE(atBen.size() == 1);
	CHECK(atBen[0].playerId == ann);
	CHECK(atBen[0].sound == SONG);
	CHECK(atBen[0].flags == RadioState::kOn);
	const auto atAnn = Told(f, 1);
	REQUIRE(atAnn.size() == 1);
	CHECK(atAnn[0].flags == (RadioState::kOn | RadioState::kYouLead));

	f.Advance(20s);
	JoinAs(f, 3, "Carol", 0x33);
	const auto atCarol = Told(f, 3);
	REQUIRE(atCarol.size() == 1);
	CHECK(atCarol[0].playerId == ann);
	CHECK(atCarol[0].positionMs >= 25000);
	CHECK(atCarol[0].positionMs < 40000);

	// Ben listens too, Ann leaves: Ben leads, and everyone hears it.
	Say(f, 2, Listens());
	Sync(f, 2);
	Clear(f, { 2, 3 });
	f.fake->Drop(1);
	for (const PeerId peer : { 2, 3 }) {
		const auto told = Told(f, peer);
		REQUIRE(told.size() == 1);
		CHECK(told[0].playerId == ben);
		CHECK(((told[0].flags & RadioState::kYouLead) != 0) == (peer == 2));
	}
}

TEST("server radio: a leader paused past its song's end is followed by the next without another word from anyone")
{
	Fixture    f;
	const auto ann = JoinAs(f, 1, "Ann", 0x11);
	const auto ben = JoinAs(f, 2, "Ben", 0x22);
	Say(f, 1, Song(0, 1));
	Say(f, 2, Listens());
	const auto led = Told(f, 2);
	REQUIRE(!led.empty());
	CHECK(led.back().playerId == ann);
	Say(f, 1, With(Song(led.back().sequence, 1, 179000), RadioState::kPaused));
	Sync(f, 1);
	Clear(f, { 1, 2 });
	f.Advance(5s);
	const auto packet = f.fake->WaitFor(2, Type(MT::kRadio));
	REQUIRE(packet);
	CHECK(Protocol::DecodeRadioState(*packet)->playerId == ben);
}

TEST("server radio: with the host's switch off nobody is told anything")
{
	Server::Options off;
	off.sharedRadio = false;
	Fixture without{ off };
	JoinAs(without, 1, "Ann", 0x11);
	JoinAs(without, 2, "Ben", 0x22);
	Say(without, 1, Song(0, 1));
	Say(without, 1, { .kind = RadioState::kPipBoy, .flags = RadioState::kOn, .frequency = 98.0f });
	Say(without, 1, { .kind = RadioState::kTape, .flags = RadioState::kOn, .source = CITY, .sound = SONG });
	CHECK(Told(without, 2).empty());
	CHECK(Told(without, 1).empty());
}

TEST("server radio: a player's Pip-Boy radio reaches the others under their name, a joiner too, and is off once they leave")
{
	Fixture          f;
	const auto       ann = JoinAs(f, 1, "Ann", 0x11);
	const RadioState on{ .kind = RadioState::kPipBoy, .flags = RadioState::kOn, .frequency = 98.0f };
	JoinAs(f, 2, "Ben", 0x22);
	Clear(f, { 1, 2 });
	auto forged = on;
	forged.playerId = 77;
	Say(f, 1, forged);
	Say(f, 1, on);  // the same again
	auto theirs = on;
	theirs.playerId = ann;
	CHECK((Told(f, 2) == std::vector{ theirs }));
	CHECK(Told(f, 1).empty());
	JoinAs(f, 3, "Carol", 0x33);
	CHECK((Told(f, 3) == std::vector{ theirs }));
	Clear(f, { 2, 3 });
	f.fake->Drop(1);
	const RadioState off{ .playerId = ann, .kind = RadioState::kPipBoy };
	CHECK((Told(f, 2) == std::vector{ off }));
	CHECK((Told(f, 3) == std::vector{ off }));
}

TEST("server radio: a player's holotape reaches the others under their name, a joiner too, and is off once they leave")
{
	Fixture          f;
	const auto       ann = JoinAs(f, 1, "Ann", 0x11);
	const RadioState tape{ .playerId = 77, .kind = RadioState::kTape, .flags = RadioState::kOn, .item = 1, .source = CITY, .sound = SONG, .positionMs = 1000, .durationMs = 60000 };
	JoinAs(f, 2, "Ben", 0x22);
	Clear(f, { 1, 2 });
	Say(f, 1, tape);
	auto theirs = tape;
	theirs.playerId = ann;
	CHECK((Told(f, 2) == std::vector{ theirs }));
	CHECK(Told(f, 1).empty());
	f.Advance(4s);
	JoinAs(f, 3, "Carol", 0x33);
	const auto joiner = Told(f, 3);
	REQUIRE(joiner.size() == 1u);
	CHECK(joiner[0].playerId == ann);
	CHECK(joiner[0].positionMs >= 5000u);
	CHECK(joiner[0].positionMs < 8000u);
	Clear(f, { 2, 3 });
	f.fake->Drop(1);
	const RadioState off{ .playerId = ann, .kind = RadioState::kTape };
	CHECK((Told(f, 2) == std::vector{ off }));
}
