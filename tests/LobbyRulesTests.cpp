// The host's Steam lobby and connections while the game is listed (src/steam/LobbyRules.h).

#include "Test.h"

#include "Protocol.h"
#include "SessionListing.h"
#include "steam/LobbyRules.h"

using namespace std::chrono_literals;
using LobbyRules::Publisher;
using Step = LobbyRules::Publisher::Step;

namespace
{
	const LobbyRules::Texts ONE{ { "name", "One" } };
	const LobbyRules::Texts TWO{ { "name", "Two" } };

	// The steps Next asks for at a_now until it wants none, each taken by Steam.
	std::vector<Step> Steps(Publisher& a_publisher, std::uint64_t a_lobby, const std::optional<LobbyRules::Texts>& a_wanted, Publisher::Clock::time_point a_now)
	{
		std::vector<Step> out;
		while (out.size() < 10) {
			const auto step = a_publisher.Next(a_lobby, a_wanted, a_now);
			if (step == Step::kNone) {
				break;
			}
			out.push_back(step);
			a_publisher.Done(step, true, a_wanted, a_now);
		}
		return out;
	}
}

TEST("lobby rules: however many strangers connect, every friend still can")
{
	for (const std::size_t players : { 2u, 4u, 32u }) {
		std::size_t strangers = 0;
		while (LobbyRules::TakesConnection(strangers, players, false)) {
			++strangers;
		}
		CHECK(strangers == players + LobbyRules::STRANGER_ROOM);
		std::size_t friends = 0;
		while (LobbyRules::TakesConnection(friends, players, true)) {
			++friends;
		}
		CHECK(friends == players + LobbyRules::FRIEND_ROOM);
	}
	CHECK(LobbyRules::STRANGER_ROOM == Protocol::MAX_WAITING_SENT);
}

TEST("lobby rules: a friend is one Steam was asked about and said yes; the list can't be flooded")
{
	FriendBook book;
	CHECK(!book.IsFriend(1));
	book.Note(1, true);
	book.Note(2, false);
	CHECK(book.IsFriend(1));
	CHECK(!book.IsFriend(2));
	book.Note(1, false);  // no longer
	CHECK(!book.IsFriend(1));
	book.Note(1, true);
	for (std::uint64_t who = 100; who < 100 + 3 * FriendBook::MAX_ACCOUNTS; ++who) {
		book.Note(who, false);
	}
	CHECK(book.Accounts().size() <= FriendBook::MAX_ACCOUNTS);
	CHECK(book.IsFriend(1));
}

TEST("lobby rules: the listing is there before the lobby is public, and the lobby is closed before the listing goes")
{
	Publisher  publisher;
	const auto now = Publisher::Clock::now();
	CHECK(Steps(publisher, 0, ONE, now).empty());  // no lobby yet
	CHECK(Steps(publisher, 7, std::nullopt, now).empty());
	CHECK((Steps(publisher, 7, ONE, now) == std::vector<Step>{ Step::kWrite, Step::kOpen }));
	CHECK(publisher.Open());
	CHECK(Steps(publisher, 7, ONE, now + 1h).empty());
	CHECK((Steps(publisher, 7, std::nullopt, now + 1h) == std::vector<Step>{ Step::kClose, Step::kErase }));
	CHECK(!publisher.Open());
	CHECK(Steps(publisher, 7, std::nullopt, now + 1h).empty());
}

TEST("lobby rules: changes wait their few seconds, closing never does")
{
	Publisher  publisher;
	const auto now = Publisher::Clock::now();
	Steps(publisher, 7, ONE, now);
	CHECK(Steps(publisher, 7, TWO, now + 4s).empty());
	CHECK((Steps(publisher, 7, TWO, now + 5s) == std::vector<Step>{ Step::kWrite }));
	CHECK(Steps(publisher, 7, ONE, now + 9s).empty());
	CHECK((Steps(publisher, 7, std::nullopt, now + 6s) == std::vector<Step>{ Step::kClose, Step::kErase }));
	CHECK((Steps(publisher, 7, ONE, now + 6s) == std::vector<Step>{ Step::kWrite, Step::kOpen }));
}

TEST("lobby rules: another lobby starts friends only and is listed anew")
{
	Publisher  publisher;
	const auto now = Publisher::Clock::now();
	Steps(publisher, 7, ONE, now);
	CHECK(publisher.Next(0, ONE, now + 1s) == Step::kNone);
	CHECK(!publisher.Open());
	CHECK((Steps(publisher, 8, ONE, now + 1s) == std::vector<Step>{ Step::kWrite, Step::kOpen }));
}

TEST("lobby rules: what Steam refuses is tried again later, closing every second, and no lobby is public with a listing half written")
{
	Publisher  publisher;
	const auto now = Publisher::Clock::now();
	REQUIRE(publisher.Next(7, ONE, now) == Step::kWrite);
	publisher.Done(Step::kWrite, false, ONE, now);
	CHECK(publisher.Next(7, ONE, now + 29s) == Step::kNone);
	CHECK(publisher.Next(7, ONE, now + 30s) == Step::kWrite);
	publisher.Done(Step::kWrite, true, ONE, now + 30s);
	REQUIRE(publisher.Next(7, ONE, now + 30s) == Step::kOpen);
	publisher.Done(Step::kOpen, false, ONE, now + 30s);
	CHECK(!publisher.Open());
	CHECK(publisher.Next(7, ONE, now + 59s) == Step::kNone);
	CHECK(publisher.Next(7, ONE, now + 60s) == Step::kOpen);
	publisher.Done(Step::kOpen, true, ONE, now + 60s);
	REQUIRE(publisher.Next(7, std::nullopt, now + 61s) == Step::kClose);
	publisher.Done(Step::kClose, false, std::nullopt, now + 61s);
	CHECK(publisher.Open());
	CHECK(publisher.Next(7, std::nullopt, now + 61s) == Step::kNone);
	CHECK(publisher.Next(7, std::nullopt, now + 62s) == Step::kClose);
	publisher.Done(Step::kClose, true, std::nullopt, now + 62s);
	CHECK(publisher.Next(7, std::nullopt, now + 62s) == Step::kErase);
}

TEST("lobby rules: a lobby that is let go of is closed first and its listing taken out, whatever it was in the middle of")
{
	Publisher  publisher;
	const auto now = Publisher::Clock::now();
	CHECK(publisher.Leaving(0).empty());
	CHECK(publisher.Next(7, std::nullopt, now) == Step::kNone);
	CHECK(publisher.Leaving(7).empty());  // friends only, never listed
	REQUIRE(publisher.Next(7, ONE, now) == Step::kWrite);
	publisher.Done(Step::kWrite, false, ONE, now);
	CHECK((publisher.Leaving(7) == std::vector<Step>{ Step::kErase }));  // half written
	Steps(publisher, 7, ONE, now + 1h);
	REQUIRE(publisher.Open());
	CHECK((publisher.Leaving(7) == std::vector<Step>{ Step::kClose, Step::kErase }));
	CHECK(publisher.Leaving(8).empty());  // not the one that is listed
	REQUIRE(publisher.Next(7, std::nullopt, now + 1h) == Step::kClose);
	publisher.Done(Step::kClose, false, std::nullopt, now + 1h);
	CHECK((publisher.Leaving(7) == std::vector<Step>{ Step::kClose, Step::kErase }));  // Steam refused: tried once more
	Steps(publisher, 7, std::nullopt, now + 2h);
	CHECK(publisher.Leaving(7).empty());
}

TEST("lobby rules: a joined game that became its lobby's owner lets go of it, a host never does")
{
	constexpr std::uint64_t LOBBY = 7, SELF = 1, HOST = 2;
	CHECK(LobbyRules::Inherited(false, LOBBY, SELF, SELF));
	CHECK(!LobbyRules::Inherited(false, LOBBY, HOST, SELF));
	CHECK(!LobbyRules::Inherited(true, LOBBY, SELF, SELF));
	CHECK(!LobbyRules::Inherited(false, 0, SELF, SELF));
	CHECK(!LobbyRules::Inherited(false, LOBBY, 0, 0));  // Steam can't say
}

TEST("lobby rules: a lobby that can't be entered is told once, by Steam's answer or for want of one")
{
	using LobbyRules::Joining;
	const auto now = Joining::Clock::now();
	Joining    joining;
	CHECK(!joining.Answered(7, true));  // never asked for
	CHECK(!joining.Answered(0, false));
	CHECK(!joining.GiveUp(now + 1h));
	CHECK(!joining.TakeFailed());

	joining.Asked(7, now);
	CHECK(joining.Lobby() == 7);
	CHECK(joining.Answered(7, true));
	CHECK(joining.Lobby() == 0);
	CHECK(!joining.GiveUp(now + 1h));
	CHECK(!joining.TakeFailed());
	joining.NobodyHosts();
	CHECK(joining.TakeFailed());
	CHECK(!joining.TakeFailed());

	joining.Asked(7, now);
	CHECK(joining.Answered(7, false));
	CHECK(joining.TakeFailed());
	CHECK(!joining.TakeFailed());
	joining.Asked(7, now);
	CHECK(joining.Answered(0, false));  // Steam didn't say which
	CHECK(joining.TakeFailed());

	joining.Asked(7, now);
	CHECK(!joining.GiveUp(now + Joining::ANSWER_WAIT - 1ms));
	CHECK(joining.GiveUp(now + Joining::ANSWER_WAIT));
	CHECK(joining.TakeFailed());
	CHECK(!joining.Answered(7, true));  // too late: it is left again
	CHECK(!joining.TakeFailed());

	joining.Asked(7, now);
	joining.Asked(8, now + 10s);  // another one instead: the first one's answer says nothing of it
	CHECK(!joining.Answered(7, false));
	CHECK(!joining.Answered(7, true));
	CHECK(joining.Lobby() == 8);
	CHECK(!joining.GiveUp(now + Joining::ANSWER_WAIT));
	CHECK(!joining.TakeFailed());
	CHECK(joining.Answered(8, true));
}

TEST("lobby rules: a lobby is somebody else's only when Steam names an owner who isn't us")
{
	CHECK(LobbyRules::SomebodyElses(2, 1));
	CHECK(!LobbyRules::SomebodyElses(1, 1));
	CHECK(!LobbyRules::SomebodyElses(0, 1));
}
