#include "ChatRules.h"
#include "ServerFixture.h"
#include "SessionFile.h"
#include "Test.h"

#include <random>
#include <string>
#include <vector>

// Text chat: what a line may hold (common/ChatRules.h), and the way of one through a real server (kReportChat, kChat).

using namespace std::chrono_literals;
using namespace TestServer;
using ChatRules::Cleaned;
using Protocol::Chat;

namespace
{
	void Say(Fixture& a_f, PeerId a_peer, std::string a_text, std::uint32_t a_claimedId = 0)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(Chat{ a_claimedId, std::move(a_text) }, MT::kReportChat));
		Sync(a_f, a_peer);
	}

	// The lines a_peer's game got since.
	std::vector<Chat> Lines(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kChat, [](auto a_data) { return Protocol::DecodeChat(a_data); });
	}

	std::string Repeated(std::string_view a_what, std::size_t a_times)
	{
		std::string out;
		for (std::size_t i = 0; i < a_times; ++i) {
			out += a_what;
		}
		return out;
	}
}

TEST("chat rules: words of any script stay as they are, and what can't be shown or could disguise a line goes")
{
	for (const std::string line : { "behind you!", "\xD0\x9D\xD0\xB5\xD1\x82, 2 & 3", "\xE6\x97\xA5\xE6\x9C\xAC", "ok \xF0\x9F\x91\x8D", "a  b", "100% {name} \\n" }) {
		CHECK(Cleaned(line) == line);
	}
	CHECK(Cleaned("<b>hi</b>") == "bhi/b");
	CHECK(Cleaned(std::string{ "a\0b\x1B\x7F" "c", 6 }) == "abc");
	CHECK(Cleaned("a\xC2\x9F" "b") == "ab");  // a control character as UTF-8 writes it
	// Marks that turn text round or can't be seen: left-to-right and right-to-left overrides and isolates, the Arabic letter
	// mark, zero-width characters, the soft hyphen, the byte order mark, tag characters.
	for (const std::string mark : { "\xE2\x80\xAE", "\xE2\x80\xAD", "\xE2\x81\xA6", "\xE2\x81\xA9", "\xD8\x9C", "\xE2\x80\x8F", "\xE2\x80\x8B", "\xE2\x80\x8D", "\xC2\xAD", "\xEF\xBB\xBF",
			 "\xF3\xA0\x81\x81" }) {
		CHECK(Cleaned("a" + mark + "b") == "ab");
		CHECK(Cleaned(mark).empty());
	}
}

TEST("chat rules: a line stays one line, its words apart, with no gap at either end")
{
	CHECK(Cleaned("one\r\ntwo\tthree\n") == "one two three");
	CHECK(Cleaned("one\xE2\x80\xA8two\xC2\x85three") == "one two three");
	CHECK(Cleaned("  hello there  ") == "hello there");
	CHECK(Cleaned("\xC2\xA0\xE3\x80\x80hi\xE2\x80\x83\n ") == "hi");
	for (const std::string nothing : { "", "   ", "\n\t", "\xE3\x80\x80", "\xE3\x85\xA4", "<>", "\x80\xFF", " \xE2\x80\x8B " }) {
		CHECK(Cleaned(nothing).empty());
	}
}

TEST("chat rules: bytes that are no UTF-8 are dropped, and the words round them stay")
{
	CHECK(Cleaned("a\x80" "b\xC3") == "ab");           // a loose byte, and a character cut short
	CHECK(Cleaned("a\xC0\xBC" "b") == "ab");           // '<' written too long
	CHECK(Cleaned("a\xED\xA0\x80" "b") == "ab");       // half of a pair
	CHECK(Cleaned("a\xF4\x90\x80\x80" "b") == "ab");  // past the last character there is
}

TEST("chat rules: a line ends after 200 characters, never inside one, and with no gap where it was cut")
{
	const std::string wide = "\xF0\x9F\x91\x8D";
	CHECK(Cleaned(Repeated("x", 200)) == Repeated("x", 200));
	CHECK(Cleaned(Repeated("x", 201)) == Repeated("x", 200));
	CHECK(Cleaned(Repeated(wide, 200)) == Repeated(wide, 200));
	CHECK(Cleaned(Repeated(wide, 300)) == Repeated(wide, 200));
	CHECK(Cleaned("  " + Repeated("x", 200)) == Repeated("x", 200));  // what was trimmed doesn't count
	CHECK(Cleaned(Repeated("x", 199) + " yz") == Repeated("x", 199));
	// The longest there is goes over the wire whole.
	const Chat longest{ 7, Repeated(wide, 200) };
	CHECK(Protocol::DecodeChat(Protocol::Encode(longest, MT::kChat)) == longest);
}

TEST("chat rules: whatever the bytes, a cleaned line is short, valid, and the same when it is cleaned again")
{
	std::mt19937                       random{ 260 };
	const std::vector<std::string>     parts{ " ", "\n", "a", "<", "\xE2\x80", "\xAE", "\x8B", "\xF0\x9F\x91\x8D", "\xC2", "\xA0", "\xE3\x80\x80", "\xD0\x9D" };
	std::uniform_int_distribution<int> length{ 0, 400 }, byte{ 0, 255 }, part{ 0, static_cast<int>(parts.size()) - 1 };
	for (int round = 0; round < 4000; ++round) {
		std::string text;
		for (int left = length(random); left > 0; --left) {
			text += round % 2 == 0 ? std::string(1, static_cast<char>(byte(random))) : parts[static_cast<std::size_t>(part(random))];
		}
		const auto line = Cleaned(text);
		REQUIRE(Name::ValidUtf8(line));
		REQUIRE(line.size() <= Protocol::MAX_CHAT_LENGTH);
		REQUIRE(Name::Characters(line) <= ChatRules::MAX_CHARACTERS);
		REQUIRE(Cleaned(line) == line);
		REQUIRE((line.empty() || (line.front() != ' ' && line.back() != ' ')));
		REQUIRE(Protocol::DecodeChat(Protocol::Encode(Chat{ 1, line }, MT::kReportChat)) == (Chat{ 1, line }));
	}
}

TEST("chat: a line reaches everyone else under its writer's own id, once, and not its writer or who joins later")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Clear(f, { 1, 2, 3 });
	Say(f, 1, "behind you!", bob);  // she says that she is Bob
	CHECK((Lines(f, 2) == std::vector{ Chat{ alice, "behind you!" } }));
	CHECK((Lines(f, 3) == std::vector{ Chat{ alice, "behind you!" } }));
	CHECK(Lines(f, 1).empty());
	Say(f, 2, "thanks");
	CHECK((Lines(f, 1) == std::vector{ Chat{ bob, "thanks" } }));
	CHECK((Lines(f, 3) == std::vector{ Chat{ bob, "thanks" } }));

	JoinAs(f, 4, "Dave");
	CHECK(Lines(f, 4).empty());
	Say(f, 1, "hi Dave");
	CHECK((Lines(f, 4) == std::vector{ Chat{ alice, "hi Dave" } }));
}

TEST("chat: one who is down in another place writes and reads as anyone")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	std::uint32_t space = 0x3C;
	for (const PeerId peer : { 1, 2 }) {
		Protocol::PlayerState state;
		state.sequence = 1;
		state.worldspace = std::exchange(space, 0x0001'0A2B);
		f.fake->Deliver(peer, Protocol::Encode(state));
	}
	Protocol::PlayerStatus down;
	down.downed = true;
	f.fake->Deliver(2, Protocol::Encode(down, MT::kReportStatus));
	Clear(f, { 1, 2 });
	Say(f, 1, "where are you?");
	CHECK((Lines(f, 2) == std::vector{ Chat{ alice, "where are you?" } }));
	Say(f, 2, "down, help");
	CHECK((Lines(f, 1) == std::vector{ Chat{ bob, "down, help" } }));
}

TEST("chat: the server cleans a line itself, and passes on none with nothing left, cut short, too long or from one who isn't in")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	Say(f, 1, " <i>run\xE2\x80\xAE\xFF ");
	CHECK((Lines(f, 2) == std::vector{ Chat{ alice, "irun" } }));

	const auto good = Protocol::Encode(Chat{ 0, "hello" }, MT::kReportChat);
	auto       longer = good;
	longer.push_back(0);
	Protocol::Writer tooLong{ MT::kReportChat };
	tooLong.U32(0);
	tooLong.LongStr(Repeated("x", Protocol::MAX_CHAT_LENGTH + 1), 0xFFFF);
	for (const auto& bad : { std::vector(good.begin(), good.end() - 1), longer, tooLong.Data(), Protocol::Encode(Chat{ 0, " \xE2\x80\x8B" }, MT::kReportChat) }) {
		f.fake->Deliver(1, bad);
		Sync(f, 1);
	}
	CHECK(Lines(f, 2).empty());

	f.fake->Connect(3);  // no hello yet
	f.fake->Deliver(3, good);
	CHECK(Lines(f, 2).empty());
	CHECK(!f.fake->Disconnected(1));
	// More characters than a line has, in the bytes one may have: the first 200.
	Say(f, 1, Repeated("x", 700));
	CHECK((Lines(f, 2) == std::vector{ Chat{ alice, Repeated("x", 200) } }));
}

TEST("chat: five lines at once, then one every two seconds; more are dropped, nobody is, and each player has their own")
{
	Fixture f;
	f.HoldClock();
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	const auto say = [&](PeerId a_from, int a_lines) {
		for (int i = 0; i < a_lines; ++i) {
			Say(f, a_from, std::to_string(i));
		}
		return Lines(f, a_from == 1 ? 2 : 1).size();
	};
	CHECK(say(1, 9) == 5);
	CHECK(say(2, 5) == 5);
	f.Advance(1900ms);
	CHECK(say(1, 1) == 0);
	f.Advance(200ms);
	CHECK(say(1, 3) == 1);
	f.Advance(1min);
	for (int i = 0; i < 20; ++i) {
		Say(f, 1, "   ");  // nothing to pass on: costs nothing
	}
	f.Advance(1s);  // (the count of all events a second)
	CHECK(say(1, 9) == 5);
	CHECK(!f.fake->Disconnected(1));
}

TEST("chat: the text is in no line of the server's log, and not in the saved session")
{
	TempSessionFile file;
	Server::Options options;
	options.sessionFile = file.path.string();
	std::vector<std::string> log;
	{
		Fixture f{ options };
		JoinAs(f, 1, "Alice");
		JoinAs(f, 2, "Bob");
		for (int i = 0; i < 8; ++i) {
			Say(f, 1, "xyzzy");  // the ones past the budget too
		}
		auto broken = Protocol::Encode(Chat{ 0, "xyzzy" }, MT::kReportChat);
		broken.push_back(0);
		f.fake->Deliver(1, broken);
		Sync(f, 1);
		CHECK(Lines(f, 2).size() == 5);
		f.server.Stop();
		log = f.LogLines();
	}
	CHECK(!log.empty());
	CHECK(std::ranges::none_of(log, [](const std::string& a_line) { return a_line.find("xyzzy") != std::string::npos; }));
	std::ifstream     in{ file.path, std::ios::binary };
	const std::string bytes{ std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
	CHECK(!bytes.empty());
	CHECK(bytes.find("xyzzy") == std::string::npos);
}
