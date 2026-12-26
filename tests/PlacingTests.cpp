// The piece somebody holds in workshop mode, shown to the others: the rules (src/game/PlacingRules.h), the message
// (Protocol::Placing) and the server passing it on.

#include "ServerFixture.h"
#include "SourceTree.h"
#include "game/PlacingRules.h"

#include <limits>
#include <numbers>
#include <thread>

using namespace TestServer;
using namespace std::chrono_literals;
using namespace PlacingRules;

namespace
{
	using Protocol::Placing;
	using Time = PlacingRules::Clock::time_point;
	constexpr std::uint32_t BED = 0x0001D971, LAMP = 0x0001D972, WORLD = 0x3C, INDOORS = 0x0001A2B3;
	constexpr auto          FRAME = 16ms;

	Held Holding(std::uint32_t a_base, float a_x = 0.0f)
	{
		return { .base = a_base, .worldspace = WORLD, .position = { a_x, 0.0f, 0.0f }, .canPlace = true };
	}

	// Our game's frames for a while, holding the same.
	std::vector<Word> Run(Sender& a_sender, const std::optional<Held>& a_held, Time& a_now, PlacingRules::Clock::duration a_for)
	{
		std::vector<Word> out;
		for (const auto end = a_now + a_for; a_now < end; a_now += FRAME) {
			if (const auto word = a_sender.Frame(a_held, a_now)) {
				out.push_back(*word);
			}
		}
		return out;
	}

	std::vector<Placing> Heard(Fixture& a_f, PeerId a_peer)
	{
		REQUIRE(a_f.fake->Settle());
		std::vector<Placing> out;
		for (const auto& packet : a_f.fake->Take(a_peer)) {
			if (Protocol::PeekType(packet) == MT::kPlacing) {
				const auto word = Protocol::DecodePlacing(packet);
				REQUIRE(word);
				out.push_back(*word);
			}
		}
		return out;
	}

	Placing Said(std::uint32_t a_sequence, std::uint32_t a_base = BED)
	{
		return a_base == 0 ? Placing{ .sequence = a_sequence } : Placing{ .sequence = a_sequence, .base = a_base, .worldspace = WORLD, .position = { static_cast<float>(a_sequence), 0.0f, 0.0f } };
	}
}

TEST("placing: scrolling through the build menu says nothing, and an object held for a moment is said once")
{
	Sender sender;
	Time   now{ 1h };
	for (std::uint32_t row = 0; row < 20; ++row) {
		CHECK(Run(sender, Holding(BED + row), now, 200ms).empty());
	}
	const auto words = Run(sender, Holding(BED), now, 1s);
	REQUIRE(words.size() == 1);
	CHECK(words[0].said.base == BED);
	CHECK(words[0].said.worldspace == WORLD);
	CHECK(words[0].said.canPlace);
	CHECK(words[0].reliable);
	CHECK(Run(sender, std::nullopt, now, 1s).size() == 1);  // its end
	CHECK(Run(sender, std::nullopt, now, 10s).empty());
}

TEST("placing: a piece that moves is said ten times a second at most, one that stays every two seconds")
{
	Sender sender;
	Time   now{ 1h };
	Run(sender, Holding(BED), now, 500ms);
	std::size_t   moves = 0;
	std::uint32_t last = 0;
	for (float x = 0.0f; x < 1000.0f; x += 10.0f, now += FRAME) {  // 1.6 s
		if (const auto word = sender.Frame(Holding(BED, x), now)) {
			++moves;
			CHECK(!word->reliable);
			CHECK(word->said.sequence > last);
			last = word->said.sequence;
		}
	}
	CHECK(moves >= 13);
	CHECK(moves <= 16);
	const auto still = Run(sender, Holding(BED, 990.0f), now, 10s);
	CHECK(still.size() >= 5);
	CHECK(still.size() <= 6);

	// Less than a unit or half a degree is no news; more is, and so is whether it can be put down, its size or its space.
	Sender other;
	Run(other, Holding(BED), now, 500ms);
	now += 200ms;
	auto held = Holding(BED, 0.5f);
	held.rotation[2] = 0.005f;
	CHECK(!other.Frame(held, now));
	held.rotation[2] = 6.29f;  // round once more: the same way
	CHECK(!other.Frame(held, now));
	for (int change = 0; change < 5; ++change) {
		held = Holding(BED);
		if (change == 0) { held.rotation[2] = -0.1f; }
		if (change == 1) { held.canPlace = false; }
		if (change == 2) { held.scale = 0.5f; }
		if (change == 3) { held.worldspace = 0, held.cell = INDOORS; }
		if (change == 4) { held.position[2] = 1.5f; }
		Sender one;
		Run(one, Holding(BED), now, 500ms);
		now += 200ms;
		CHECK(one.Frame(held, now));
	}
}

TEST("placing: another object ends the one before it at once, and is said once it was held for a moment")
{
	Sender sender;
	Time   now{ 1h };
	Run(sender, Holding(BED), now, 1s);
	const auto end = sender.Frame(Holding(LAMP), now);
	REQUIRE(end);
	CHECK(end->said.base == 0);
	CHECK(end->reliable);
	now += FRAME;
	CHECK(Run(sender, Holding(LAMP), now, 250ms).empty());
	const auto next = Run(sender, Holding(LAMP), now, 500ms);
	REQUIRE(next.size() == 1);
	CHECK(next[0].said.base == LAMP);
	CHECK(next[0].said.sequence > end->said.sequence);

	// Another session hears of it as new, with numbers that go on.
	sender.Forget();
	const auto again = Run(sender, Holding(LAMP), now, 500ms);
	REQUIRE(again.size() == 1);
	CHECK(again[0].reliable);
	CHECK(again[0].said.sequence > next[0].said.sequence);

	// What no word may carry isn't said.
	auto broken = Holding(BED);
	broken.position[1] = std::numeric_limits<float>::quiet_NaN();
	Sender fresh;
	CHECK(Run(fresh, broken, now, 5s).empty());
	auto ours = Holding(0xFF000123);  // made at runtime
	CHECK(Run(fresh, ours, now, 5s).empty());
}

TEST("placing: a friend's piece glides to where the newest word has it, and an older word changes nothing")
{
	Shown shown;
	Time  now{ 1h };
	auto  word = Said(5);
	word.playerId = 3;
	word.position = { 0.0f, 0.0f, 0.0f };
	word.rotation = { 0.0f, 0.0f, 3.1f };
	CHECK(shown.Hear(word, now));
	REQUIRE(shown.Now(now).size() == 1);
	CHECK(shown.Now(now)[0].pose.position[0] == 0.0f);
	CHECK(shown.Now(now)[0].fade == FADE_BLOCKED);
	word.sequence = 6;
	word.position[0] = 100.0f;
	word.rotation[2] = -3.1f;  // a little further round, not all the way back
	word.canPlace = true;
	now += 1s;
	CHECK(shown.Hear(word, now));
	const auto half = shown.Now(now + GLIDE / 2);
	REQUIRE(half.size() == 1);
	CHECK(std::abs(half[0].pose.position[0] - 50.0f) < 1.0f);
	CHECK(std::abs(half[0].pose.rotation[2]) > 3.1f);
	CHECK(half[0].fade == FADE);
	CHECK(shown.Now(now + 1s)[0].pose.position[0] == 100.0f);

	auto old = word;
	old.position[0] = -500.0f;
	CHECK(!shown.Hear(old, now + 1s));
	old.sequence = 4;
	CHECK(!shown.Hear(old, now + 1s));
	CHECK(shown.Now(now + 1s)[0].pose.position[0] == 100.0f);

	// Another object, or one far off, is there at once.
	word.sequence = 7;
	word.position[0] = 5000.0f;
	CHECK(shown.Hear(word, now + 1s));
	CHECK(shown.Now(now + 1s)[0].pose.position[0] == 5000.0f);
	word.sequence = 8;
	word.base = LAMP;
	word.position[0] = 5100.0f;
	CHECK(shown.Hear(word, now + 1s));
	CHECK(shown.Now(now + 1s)[0].pose.position[0] == 5100.0f);
}

TEST("placing: a friend's piece goes with its end, their leaving, or five seconds without a word")
{
	Shown shown;
	Time  now{ 1h };
	auto  word = Said(5);
	word.playerId = 3;
	shown.Hear(word, now);
	auto other = word;
	other.playerId = 4;
	shown.Hear(other, now);
	CHECK(shown.Now(now).size() == 2);
	auto end = Said(7, 0);
	end.playerId = 3;
	CHECK(shown.Hear(end, now));
	CHECK(shown.Now(now).size() == 1);
	word.sequence = 6;
	CHECK(!shown.Hear(word, now));  // a move from before the end, come late
	CHECK(shown.Now(now).size() == 1);
	CHECK(shown.Now(now + SILENCE - 1ms).size() == 1);
	CHECK(shown.Now(now + SILENCE).empty());
	other.sequence = 1;  // their game started again
	CHECK(!shown.Hear(other, now + 1s));
	CHECK(shown.Hear(other, now + SILENCE));
	CHECK(shown.Now(now + SILENCE).size() == 1);
	shown.Left(4);
	CHECK(shown.Now(now + SILENCE).empty());
	CHECK(shown.Hear(other, now + SILENCE));  // back, and counting from the start
	shown.Clear();
	CHECK(shown.Now(now + SILENCE).empty());
}

TEST("placing: a friend's piece is shown in our own cell or worldspace only, and not from far off")
{
	View view{ .cell = 0, .worldspace = WORLD };
	view.pose.position = { SEEN_FROM - 1.0f, 0.0f, 0.0f };
	CHECK(InSight(view, { 0, WORLD, {} }));
	CHECK(!InSight(view, { 0, WORLD + 1, {} }));
	CHECK(!InSight(view, { INDOORS, WORLD, {} }));
	CHECK(!InSight(view, { 0, 0, {} }));
	view.pose.position[0] = SEEN_FROM + 1.0f;
	CHECK(!InSight(view, { 0, WORLD, {} }));
	const View inside{ .cell = INDOORS, .worldspace = 0 };
	CHECK(InSight(inside, { INDOORS, 0, {} }));
	CHECK(!InSight(inside, { INDOORS + 1, 0, {} }));
	CHECK(!InSight(inside, { 0, WORLD, {} }));
}

TEST("placing: a word is read back as it was written, and one with a bad number is refused")
{
	Placing word{ 3, 9, BED, 0, WORLD, { 1.0f, 2.0f, 3.0f }, { 0.1f, 0.2f, 0.3f }, 1.5f, true };
	CHECK(Protocol::DecodePlacing(Protocol::Encode(word)) == word);
	CHECK((Protocol::DecodePlacing(Protocol::Encode(Placing{ .playerId = 3, .sequence = 9 })) == Placing{ .playerId = 3, .sequence = 9 }));
	const auto refused = [&](auto a_change) {
		auto bad = word;
		a_change(bad);
		CHECK(!Protocol::DecodePlacing(Protocol::Encode(bad)));
	};
	constexpr auto NAN_F = std::numeric_limits<float>::quiet_NaN();
	refused([](Placing& m) { m.position[1] = NAN_F; });
	refused([](Placing& m) { m.position[0] = 1.0e9f; });
	refused([](Placing& m) { m.rotation[2] = std::numeric_limits<float>::infinity(); });
	refused([](Placing& m) { m.scale = 0.0f; });
	refused([](Placing& m) { m.scale = 101.0f; });
	refused([](Placing& m) { m.scale = NAN_F; });
	refused([](Placing& m) { m.base = 0xFF000123; });
	refused([](Placing& m) { m.cell = INDOORS; });  // in both
	refused([](Placing& m) { m.worldspace = 0; });  // in neither
	auto bytes = Protocol::Encode(word);
	bytes.back() = 2;
	CHECK(!Protocol::DecodePlacing(bytes));
	bytes.back() = 1;
	bytes.push_back(0);
	CHECK(!Protocol::DecodePlacing(bytes));

	CHECK(Protocol::IsNewerSequence(2, 1));
	CHECK(!Protocol::IsNewerSequence(1, 1));
	CHECK(!Protocol::IsNewerSequence(1, 2));
	CHECK(Protocol::IsNewerSequence(3, 0xFFFFFFFE));
}

TEST("placing: the server passes a held piece on as the sender's, and nothing old, and no end of nothing")
{
	Fixture f;
	f.HoldClock();
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	const auto bob = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(alice);
	REQUIRE(bob);
	const auto say = [&](Placing a_word) { f.fake->Deliver(1, Protocol::Encode(a_word)); };
	say(Said(1, 0));
	CHECK(Heard(f, 2).empty());  // she showed none
	auto word = Said(2);
	word.playerId = bob->playerId;  // whoever it names
	say(word);
	auto heard = Heard(f, 2);
	REQUIRE(heard.size() == 1);
	word.playerId = alice->playerId;
	CHECK(heard[0] == word);
	CHECK(Heard(f, 1).empty());
	say(Said(2));
	say(Said(1));
	CHECK(Heard(f, 2).empty());
	say(Said(4, 0));
	say(Said(3));     // a move that came late
	say(Said(5, 0));  // ended already
	heard = Heard(f, 2);
	REQUIRE(heard.size() == 1);
	CHECK((heard[0] == Placing{ .playerId = alice->playerId, .sequence = 4 }));

	// One who isn't in yet says nothing to anybody.
	f.fake->Connect(3);
	f.fake->Deliver(3, Protocol::Encode(Said(1)));
	CHECK(Heard(f, 2).empty());
}

TEST("placing: a flood is cut to its budget, its end still goes on, and it costs the player nothing else")
{
	Fixture f;
	f.HoldClock();
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	std::uint32_t sequence = 0;
	const auto    flood = [&] {
		for (int i = 0; i < 1000; ++i) {
			f.fake->Deliver(1, Protocol::Encode(Said(++sequence)));
		}
	};
	flood();
	CHECK(Heard(f, 2).size() == Protocol::PLACING_BURST);
	f.Advance(1s);
	flood();
	const auto next = Heard(f, 2).size();
	CHECK(next >= Protocol::PLACING_PER_SECOND);
	CHECK(next <= Protocol::PLACING_PER_SECOND + 1);
	f.fake->Deliver(1, Protocol::Encode(Said(++sequence, 0)));
	f.fake->Deliver(1, Protocol::Encode(Said(++sequence, 0)));
	const auto heard = Heard(f, 2);
	REQUIRE(heard.size() == 1);
	CHECK(heard[0].base == 0);
	CHECK(!f.Logged("sends too many events"));
}

TEST("placing: a player who leaves while holding a piece takes it with them, and one who comes back can show another")
{
	Fixture f;
	f.HoldClock();
	const auto alice = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(alice);
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	f.fake->Deliver(1, Protocol::Encode(Said(41)));
	CHECK(Heard(f, 2).size() == 1);
	f.fake->Drop(1);
	auto heard = Heard(f, 2);
	REQUIRE(heard.size() == 1);
	CHECK((heard[0] == Placing{ .playerId = alice->playerId, .sequence = 42 }));
	REQUIRE(f.Join(3, Fixture::MakeHello("Alice")));
	f.fake->Deliver(3, Protocol::Encode(Said(1)));
	CHECK(Heard(f, 2).size() == 1);

	// Whoever joins now hears of it with the next word: two seconds at most.
	REQUIRE(f.Join(4, Fixture::MakeHello("Carol")));
	CHECK(Heard(f, 4).empty());
	f.fake->Deliver(3, Protocol::Encode(Said(2)));
	CHECK(Heard(f, 4).size() == 1);
}

TEST("placing: the server sends the first word of a piece and its end reliably, and the moves between them not")
{
	Fixture f;
	f.HoldClock();
	REQUIRE(f.Join(1, Fixture::MakeHello("Alice")));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	f.fake->Take(2);
	const auto say = [&](Placing a_word) { f.fake->Deliver(1, Protocol::Encode(a_word)); };
	say(Said(1));
	say(Said(2));
	say(Said(3));
	say(Said(4, 0));
	say(Said(5, LAMP));
	REQUIRE(f.fake->Settle());
	std::vector<bool> reliable;
	for (const auto& sent : f.fake->TakeSent(2)) {
		if (Protocol::PeekType(sent.data) == MT::kPlacing) {
			reliable.push_back(sent.reliable);
		}
	}
	CHECK((reliable == std::vector<bool>{ true, false, false, true, true }));
}

TEST("placing: a turn goes to the other game as three angles and comes out the same, stood on end too")
{
	for (const float x : { -3.0f, -0.4f, 0.0f, 1.2f, 2.9f }) {
		for (const float y : { -std::numbers::pi_v<float> / 2, -0.7f, 0.0f, 0.3f, std::numbers::pi_v<float> / 2 }) {
			for (const float z : { -2.5f, 0.0f, 0.9f, 3.1f }) {
				const auto turn = PlacingRules::MatrixOf({ x, y, z });
				const auto back = PlacingRules::MatrixOf(PlacingRules::AnglesOf(turn));
				for (std::size_t row = 0; row < 3; ++row) {
					for (std::size_t column = 0; column < 3; ++column) {
						CHECK(std::abs(turn[row][column] - back[row][column]) < 1e-3f);
					}
				}
			}
		}
	}
	const auto angles = PlacingRules::AnglesOf(PlacingRules::MatrixOf({ 0.2f, -0.3f, 1.5f }));
	CHECK(PlacingRules::Apart(angles, { 0.2f, -0.3f, 1.5f }) < 1e-3f);
}

namespace
{
	std::string CodeOf(std::string_view a_file)
	{
		const auto root = SourceTree::Root();
		if (root) {
			for (auto& [file, code] : SourceTree::PluginCode(*root)) {
				if (file == a_file) {
					std::erase(code, '\r');
					return code;
				}
			}
		}
		return {};
	}

	std::size_t Times(std::string_view a_code, std::string_view a_text)
	{
		std::size_t times = 0;
		for (auto at = a_code.find(a_text); at != std::string_view::npos; at = a_code.find(a_text, at + a_text.size())) {
			++times;
		}
		return times;
	}

	// The body of the function that starts so.
	std::string_view BodyOf(std::string_view a_code, std::string_view a_start, std::string_view a_end = "\n\t}\n")
	{
		const auto at = a_code.find(a_start);
		return at == std::string_view::npos ? std::string_view{} : a_code.substr(at, a_code.find(a_end, at) - at);
	}
}

// Our copies hang in the cells' 3D: they come off before a save or a load, at the session's end and after a load, and are
// kept unfreed at the game's exit.
TEST("placing: the copies come off before a save, a load and the session's end, and are kept at the game's exit")
{
	const auto session = CodeOf("src/net/Session.cpp");
	REQUIRE(!session.empty());
	CHECK(Times(session, "PlacingPreview::DropAll();") == 1);
	CHECK(Times(BodyOf(session, "void OnBeforeSaveOrLoad(bool a_load, std::string_view a_save)"), "PlacingPreview::DropAll();") == 1);
	CHECK(Times(session, "PlacingPreview::Release();") == 2);
	CHECK(Times(BodyOf(session, "void OnGameLoaded(bool a_newGame)"), "PlacingPreview::Release();") == 1);
	CHECK(session.find("PlacingPreview::Release();") > session.find("void OnDisconnected()"));
	const auto shutdown = BodyOf(session, "void Shutdown()");
	CHECK(shutdown.find("PlacingPreview::AtExit();") < shutdown.find("client->Disconnect();"));
	CHECK(Times(session, "PlacingPreview::OnPlayerLeft(msg->playerId);") == 1);
}

// The table that keeps a copy drawn is keyed by its address: one left in it would name freed memory. And the drop before a
// save may run on the load's thread, where nothing of the engine's is freed.
TEST("placing: a copy is put in the always drawn table as it is hung and taken out as it comes off, and a drop frees nothing")
{
	const auto code = CodeOf("src/game/PlacingPreview.cpp");
	REQUIRE(!code.empty());
	CHECK(Times(code, "->AttachChild(") == 1);
	CHECK(Times(code, "->DetachChild(") == 1);
	CHECK(Times(code, "KeepVisible(KEEP_VISIBLE,") == 1);
	CHECK(Times(code, "KeepVisible(KEEP_VISIBLE_END,") == 1);
	const auto hang = BodyOf(code, "bool Hang(", "\n\t\t}\n");
	CHECK(hang.find("->AttachChild(") < hang.find("KeepVisible(KEEP_VISIBLE,"));
	const auto takeOff = BodyOf(code, "void TakeOff(", "\n\t\t}\n");
	CHECK(takeOff.find("KeepVisible(KEEP_VISIBLE_END,") < takeOff.find("->DetachChild("));
	const auto drop = BodyOf(code, "void DropAll()");
	CHECK(drop.find("TakeOff(piece);") < drop.find("parked.push_back(std::move(piece));"));
	CHECK(Times(drop, "parked.push_back(std::move(piece));") == 1);
	CHECK(Times(drop, "parked.clear();") == 0);
	const auto frame = BodyOf(code, "void Frame()");
	CHECK(frame.find("Hud::LoadingScreenUp()") < frame.find("parked.clear();"));
}
