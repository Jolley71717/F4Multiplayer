// Friends' logs in one bug report, the games' side (src/ReportShare.h) and its files (src/ReportBundle.h). Every name and
// address here is made up.

#include "Test.h"

#include "ReportBook.h"
#include "ReportBundle.h"
#include "ReportShare.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <vector>

using namespace std::chrono_literals;
using Protocol::ReportAnswer;
using Protocol::ReportAsked;
using Protocol::ReportPiece;
using Protocol::ReportWord;
using ReportShare::Stage;
using State = ReportShare::Asker::State;

namespace
{
	constexpr std::uint32_t ME = 1, BEN = 2, CAT = 3;
	constexpr auto          FULL = static_cast<std::uint32_t>(Protocol::MAX_REPORT_PIECE);
	constexpr const char*   STAMP = "2026-12-24_10-00-00";

	const auto T0 = ReportShare::Clock::time_point{} + 1h;

	std::vector<std::uint8_t> Raw(std::string_view a_text) { return { a_text.begin(), a_text.end() }; }

	ReportShare::Asker OpenAsk(std::uint32_t a_ask = 7)
	{
		ReportShare::Asker asker;
		CHECK(asker.Ask(STAMP));
		asker.OnAsked({ a_ask, ME, false }, ME);
		asker.OnAnswer({ a_ask, BEN, ReportWord::kAsked }, "Ben");
		asker.OnAnswer({ a_ask, CAT, ReportWord::kAsked }, "Cat");
		return asker;
	}

	Stage StageOf(const ReportShare::Asker& a_asker, std::uint32_t a_id)
	{
		const auto at = std::ranges::find(a_asker.Friends(), a_id, &ReportShare::Friend::id);
		REQUIRE(at != a_asker.Friends().end());
		return at->stage;
	}

	struct Folder
	{
		std::filesystem::path path = Test::TempPath("f4mp-friends-logs", "");
		Folder() { std::filesystem::create_directories(path); }
		~Folder()
		{
			std::error_code error;
			std::filesystem::remove_all(path, error);
		}
		void Put(const std::string& a_name, std::string_view a_text) const
		{
			std::ofstream out{ path / a_name, std::ios::binary | std::ios::trunc };
			out << a_text;
		}
		[[nodiscard]] std::string Read(const std::string& a_name) const
		{
			std::ifstream in{ path / a_name, std::ios::binary };
			return { std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{} };
		}
		[[nodiscard]] bool Has(const std::string& a_name) const { return std::filesystem::exists(path / a_name); }
	};

	ReportScrub::Known Names()
	{
		ReportScrub::Known known;
		known.paths.push_back({ "C:\\Users\\Wanda", "%USERPROFILE%" });
		known.names.push_back({ "Wanda", "%USERNAME%" });
		known.names.push_back({ "Bob", "<player A>" });
		return known;
	}
}

TEST("friends' logs: nothing is sent without a yes, and it goes in pieces at the pace, only from our turn on")
{
	ReportShare::Sender sender;
	CHECK(!sender.OnAsked({ 4, BEN, false }, ME));  // only told of the moment
	CHECK(!sender.Asked());
	CHECK(sender.OnAsked({ 5, BEN, true }, ME));
	sender.OnAnswer({ 5, ME, ReportWord::kBegin }, T0);  // a server that hurries: no yes, no piece
	CHECK(!sender.Next(T0, 0));

	const std::string text(FULL + 3, 'a');
	const auto        yes = sender.Yes(sender.Asked()->serial, text);
	REQUIRE(yes);
	CHECK(yes->ask == 5 && yes->word == ReportWord::kYes && yes->size == text.size());
	CHECK(sender.To() == BEN);
	CHECK(!sender.Next(T0, 0));  // not our turn yet
	sender.OnAnswer({ 4, ME, ReportWord::kBegin }, T0);
	CHECK(!sender.Next(T0, 0));  // of another ask
	sender.OnAnswer({ 5, ME, ReportWord::kBegin }, T0);
	const auto first = sender.Next(T0, 0);
	REQUIRE(first);
	CHECK(first->ask == 5 && first->offset == 0 && first->data.size() == FULL);
	CHECK(!sender.Next(T0 + ReportShare::PIECE_EVERY - 1ms, 0));
	CHECK(!sender.Next(T0 + 1s, ReportShare::QUEUE_MAX + 1));  // play goes first
	const auto last = sender.Next(T0 + 1s, std::nullopt);      // a connection that can't say: the pace alone
	REQUIRE(last);
	CHECK(last->offset == FULL && last->data.size() == 3);
	CHECK(sender.To() == 0);
	CHECK(!sender.Next(T0 + 1h, 0));
}

TEST("friends' logs: Send answers the question its page was drawn for, and no other")
{
	ReportShare::Sender sender;
	sender.OnAsked({ 1, BEN, true }, ME);
	const auto drawn = sender.Asked()->serial;

	sender.OnAnswer({ 1, ME, ReportWord::kNoAnswer }, T0);  // it lapsed
	CHECK(!sender.Asked());
	CHECK(!sender.Yes(drawn, "log"));
	CHECK(!sender.No(drawn));

	// Another session's server begins at 1 again: the same number, another question.
	sender.Reset();
	sender.OnAsked({ 1, CAT, true }, ME);
	CHECK(!sender.Yes(drawn, "log"));
	CHECK(sender.To() == 0);
	REQUIRE(sender.Asked());
	const auto now = sender.Asked()->serial;
	CHECK(sender.Yes(now, "log"));
	CHECK(!sender.Yes(now, "log"));
}

TEST("friends' logs: a report that couldn't be saved here, or is too long, is not sent; a yes can be taken back")
{
	ReportShare::Sender sender;
	for (const auto& text : { std::string{}, std::string(Protocol::MAX_REPORT_BYTES + 1, 'a') }) {
		sender.OnAsked({ 1, BEN, true }, ME);
		const auto answer = sender.Yes(sender.Asked()->serial, text);
		REQUIRE(answer);
		CHECK(answer->word == ReportWord::kCant && answer->size == 0);
		CHECK(sender.To() == 0);
	}
	CHECK(!sender.Stop());
	sender.OnAsked({ 2, BEN, true }, ME);
	sender.Yes(sender.Asked()->serial, std::string(3 * FULL, 'a'));
	sender.OnAnswer({ 2, ME, ReportWord::kBegin }, T0);
	CHECK(sender.Next(T0, 0));
	const auto stop = sender.Stop();
	REQUIRE(stop);
	CHECK(stop->ask == 2 && stop->word == ReportWord::kStopped);
	CHECK(!sender.Next(T0 + 1h, 0));
}

TEST("friends' logs: the asker takes pieces for its own open ask alone, from whoever's turn it is")
{
	ReportShare::Asker idle;
	idle.OnAsked({ 7, ME, false }, ME);  // never asked
	idle.OnAnswer({ 7, BEN, ReportWord::kAsked }, "Ben");
	CHECK(idle.Friends().empty());
	CHECK(!idle.OnPiece({ 7, BEN, 0, Raw("x") }));

	auto asker = OpenAsk();
	CHECK(!asker.Ask("again"));
	CHECK(!asker.OnPiece({ 7, BEN, 0, Raw("log") }));  // no yes
	asker.OnAnswer({ 7, BEN, ReportWord::kBegin }, "");
	CHECK(!asker.OnPiece({ 7, BEN, 0, Raw("log") }));  // a turn without a yes is none
	asker.OnAnswer({ 7, BEN, ReportWord::kYes, 3 }, "");
	CHECK(StageOf(asker, BEN) == Stage::kNext);
	CHECK(!asker.OnPiece({ 7, BEN, 0, Raw("log") }));  // not their turn
	asker.OnAnswer({ 7, CAT, ReportWord::kYes, 3 }, "");
	asker.OnAnswer({ 7, BEN, ReportWord::kBegin }, "");
	asker.OnAnswer({ 7, CAT, ReportWord::kBegin }, "");  // two at once: the second waits here too
	CHECK(StageOf(asker, CAT) == Stage::kNext);
	CHECK(!asker.OnPiece({ 6, BEN, 0, Raw("log") }));  // another ask's
	CHECK(!asker.OnPiece({ 7, CAT, 0, Raw("log") }));
	const auto whole = asker.OnPiece({ 7, BEN, 0, Raw("log") });
	REQUIRE(whole);
	CHECK(whole->player == BEN && whole->text == "log");
	CHECK(StageOf(asker, BEN) == Stage::kReceived);
	asker.OnSaved("another stamp", BEN, true);
	CHECK(StageOf(asker, BEN) == Stage::kReceived);
	asker.OnSaved(STAMP, BEN, true);
	CHECK(StageOf(asker, BEN) == Stage::kSaved);
	asker.OnAnswer({ 7, CAT, ReportWord::kStopped }, "");
	CHECK(asker.Now() == State::kOver);
	CHECK(asker.Ask("next"));
}

TEST("friends' logs: the asker holds the size and the order itself")
{
	auto big = OpenAsk();
	big.OnAnswer({ 7, BEN, ReportWord::kYes, static_cast<std::uint32_t>(Protocol::MAX_REPORT_BYTES) + 1 }, "");
	CHECK(StageOf(big, BEN) == Stage::kWaiting);

	for (const auto& bad : { ReportPiece{ 7, BEN, 0, Raw("four") }, ReportPiece{ 7, BEN, 1, Raw("ab") } }) {
		auto asker = OpenAsk();
		asker.OnAnswer({ 7, BEN, ReportWord::kYes, 3 }, "");
		asker.OnAnswer({ 7, BEN, ReportWord::kBegin }, "");
		CHECK(!asker.OnPiece(bad));
		CHECK(StageOf(asker, BEN) == Stage::kStopped);
		CHECK(!asker.OnPiece({ 7, BEN, 0, Raw("log") }));
	}
}

TEST("friends' logs: an ask is over when it is refused, when nobody can be asked and when the session ends")
{
	ReportShare::Asker asker;
	asker.Ask(STAMP);
	asker.OnAnswer({ 0, ME, ReportWord::kRefused }, "");
	CHECK(asker.Now() == State::kRefused);

	CHECK(asker.Ask(STAMP));
	asker.OnAsked({ 2, BEN, true }, ME);  // another's, at the same moment
	CHECK(asker.Now() == State::kAsking);
	asker.OnAsked({ 3, ME, false }, ME);
	CHECK(asker.Now() == State::kOver);  // alone
	asker.OnAnswer({ 3, BEN, ReportWord::kNo }, "Ben");
	CHECK(asker.Now() == State::kOver);  // their earlier no still holds
	CHECK(StageOf(asker, BEN) == Stage::kNo);

	auto ended = OpenAsk();
	ended.OnAnswer({ 7, CAT, ReportWord::kNo }, "");
	ended.OnSessionEnded();
	CHECK(ended.Now() == State::kOver);
	CHECK(StageOf(ended, BEN) == Stage::kStopped && StageOf(ended, CAT) == Stage::kNo);
	CHECK(ended.Ask("next"));
}

TEST("friends' logs: names, addresses and user folders across a piece's border never leave, and arrive as they were scrubbed")
{
	// Each of these lies across each border of the first pieces, whatever the scrub before it did to the lengths: filler
	// lines are all of a length no secret has, and the secret's line moves over the border one byte at a time.
	for (const std::string secret : { "Bob", "Wanda", "198.51.100.77", "C:\\Users\\Wanda\\Documents" }) {
		for (std::size_t shift = 0; shift < secret.size() + 2; ++shift) {
			std::string log(FULL - secret.size() - 1 + shift, '.');
			log[100] = '\n';
			log += " " + secret + " \nend\n";
			const auto scrubbed = ReportScrub::Text(log, Names());

			ReportShare::Sender sender;
			sender.OnAsked({ 7, ME, true }, BEN);
			REQUIRE(sender.Yes(sender.Asked()->serial, scrubbed));
			sender.OnAnswer({ 7, BEN, ReportWord::kBegin }, T0);
			auto asker = OpenAsk();
			asker.OnAnswer({ 7, BEN, ReportWord::kYes, static_cast<std::uint32_t>(scrubbed.size()) }, "");
			asker.OnAnswer({ 7, BEN, ReportWord::kBegin }, "");
			std::string                       wire;
			std::optional<ReportShare::Whole> whole;
			for (auto now = T0; !whole && now < T0 + 10s; now += ReportShare::PIECE_EVERY) {
				auto piece = sender.Next(now, 0);
				REQUIRE(piece);
				wire.append(piece->data.begin(), piece->data.end());
				piece->playerId = BEN;
				whole = asker.OnPiece(*piece);
			}
			REQUIRE(whole);
			CHECK(whole->text == scrubbed);
			CHECK(wire == scrubbed);
			for (const auto* gone : { "Bob", "Wanda", "198.51.100.77" }) {
				CHECK(wire.find(gone) == std::string::npos);
			}
		}
	}
}

TEST("friends' logs: what comes in keeps its text and line breaks, and no other control character")
{
	CHECK(ReportShare::Clean("a\tb\r\n\x1B[31mc\x7F\n" + std::string(1, '\0') + "d") == "a\tb\n[31mc\nd");
}

TEST("friends' logs: a game sends no faster than the server lets it")
{
	CHECK(1000.0 / static_cast<double>(ReportShare::PIECE_EVERY.count()) * 2 <= ReportBook::PIECES_PER_SECOND);
}

TEST("report bundle: a report for a friend is cut to size, scrubbed, and what is sent is what was saved")
{
	Folder      folder;
	std::string longLog;
	while (longLog.size() < 4 * 1024 * 1024) {
		longLog += "[info] Bob was here, C:\\Users\\Wanda\\Documents, 198.51.100.77\n";
	}
	for (const auto* name : { "F4Multiplayer.log", "F4Multiplayer.1.log", "crash-2026-12-24-09-00-00.log", "F4Multiplayer-crash-2026-12-24_09-00-00.txt", "F4Multiplayer-hang-2026-12-24_09-00-00.txt" }) {
		folder.Put(name, longLog);
	}
	const ReportBundle::Facts facts{ "0.36.0.0", "2026-12-24 10:00:00", "for player 1's bug report", true };
	const auto                sent = ReportBundle::WriteSent(folder.path, "F4Multiplayer.log", STAMP, facts, Names(), Protocol::MAX_REPORT_BYTES);
	REQUIRE(sent.written.error.empty());
	CHECK(sent.written.path == folder.path / "F4Multiplayer-report-2026-12-24_10-00-00-sent.txt");
	CHECK(sent.text == folder.Read("F4Multiplayer-report-2026-12-24_10-00-00-sent.txt"));
	CHECK(sent.text.size() > 1024 * 1024 && sent.text.size() <= Protocol::MAX_REPORT_BYTES);
	CHECK(sent.text.find("the rest is left out") == std::string::npos);  // each file's share leaves room for the labels
	CHECK(ReportScrub::Text(sent.text, Names()) == sent.text);  // scrubbed again as it arrives: nothing more goes, our version neither
	for (const auto* gone : { "Bob", "Wanda", "198.51.100.77", "issues/new" }) {
		CHECK(sent.text.find(gone) == std::string::npos);
	}
	for (const auto* name : { "F4Multiplayer.log", "F4Multiplayer.1.log", "crash-2026-12-24-09-00-00.log" }) {
		CHECK(sent.text.find(std::format("===== end of {} =====", name)) != std::string::npos);
	}

	// Smaller still: cut at a line's end, and it says so.
	const auto small = ReportBundle::WriteSent(folder.path, "F4Multiplayer.log", STAMP, facts, Names(), 5000);
	CHECK(small.text.size() <= 5000 && small.text.ends_with(" may be ...]\n"));

	const auto failed = ReportBundle::WriteSent(folder.path / "missing", "F4Multiplayer.log", STAMP, facts, Names(), 5000);
	CHECK(!failed.written.error.empty());
	CHECK(failed.text.empty());  // not saved: nothing to send
}

TEST("report bundle: a friend's file is named by our stamp and their number, scrubbed again, and goes with its report")
{
	Folder folder;
	folder.Put("F4Multiplayer.log", "ours\n");
	const ReportBundle::Facts facts{ "0.36.0", "2026-12-24 10:00:00", "asked for in the menu" };
	REQUIRE(ReportBundle::Write(folder.path, "F4Multiplayer.log", STAMP, facts, Names()).error.empty());
	const auto saved = ReportBundle::SaveFriend(folder.path, STAMP, 2, "Bob's log\n", Names());
	REQUIRE(saved.error.empty());
	CHECK(folder.Read("F4Multiplayer-report-2026-12-24_10-00-00-player2.txt") == "<player A>'s log\n");

	// Not taken for a report of ours, nor for one half-written.
	const std::vector<std::string> names{ "F4Multiplayer-report-2026-12-24_10-00-00.txt", "F4Multiplayer-report-2026-12-24_10-00-00-player2.txt" };
	CHECK(ReportBundle::FilesToRemove(names).empty());
	CHECK(ReportBundle::Newest(names, ReportBundle::FILE_PREFIX) == names[0]);

	for (int minute = 1; minute <= 3; ++minute) {
		CHECK(folder.Has("F4Multiplayer-report-2026-12-24_10-00-00-player2.txt"));
		REQUIRE(ReportBundle::Write(folder.path, "F4Multiplayer.log", std::format("2026-12-24_10-0{}-00", minute), facts, Names()).error.empty());
	}
	CHECK(!folder.Has("F4Multiplayer-report-2026-12-24_10-00-00.txt"));
	CHECK(!folder.Has("F4Multiplayer-report-2026-12-24_10-00-00-player2.txt"));
}

TEST("report bundle: of what was sent to friends the newest three copies stay, and files that aren't ours are left alone")
{
	const std::vector<std::string> names{
		"F4Multiplayer-report-2026-12-24_10-00-01-sent.txt",
		"F4Multiplayer-report-2026-12-24_10-00-02-sent.txt",
		"F4Multiplayer-report-2026-12-24_10-00-03-sent.txt",
		"F4Multiplayer-report-2026-12-24_10-00-04-sent.txt",
		"F4Multiplayer-report-2026-12-24_10-00-05-sent.txt.tmp",
		"F4Multiplayer-report-2026-12-24_10-00-06-player.txt",
		"F4Multiplayer-report-2026-12-24_10-00-06-player2b.txt",
		"F4Multiplayer-report-2026-12-24_10-00-06 (copy).txt",
		"F4Multiplayer-report-mine.txt",
	};
	auto gone = ReportBundle::FilesToRemove(names);
	std::ranges::sort(gone);
	CHECK((gone == std::vector<std::string>{ names[0], names[4] }));
}
