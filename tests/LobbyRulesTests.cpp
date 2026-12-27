// What becomes of a Steam lobby our player asked for, made or joined (src/steam/LobbyRules.h).

#include "Test.h"

#include "steam/LobbyRules.h"

using namespace std::chrono_literals;

TEST("lobby rules: a joined game that became its lobby's owner lets go of it, a host never does")
{
	constexpr std::uint64_t LOBBY = 7, SELF = 1, HOST = 2;
	CHECK(LobbyRules::Inherited(false, LOBBY, SELF, SELF));
	CHECK(!LobbyRules::Inherited(false, LOBBY, HOST, SELF));
	CHECK(!LobbyRules::Inherited(true, LOBBY, SELF, SELF));
	CHECK(!LobbyRules::Inherited(false, 0, SELF, SELF));
	CHECK(!LobbyRules::Inherited(false, LOBBY, 0, 0));  // Steam can't say
}

TEST("lobby rules: the host lets in its lobby's members and its friends, and on old Fallout 4 the members alone")
{
	constexpr std::uint64_t SOMEBODY = 5;
	for (const bool membersOnly : { false, true }) {
		CHECK(LobbyRules::Lets(true, SOMEBODY, true, false, membersOnly));
		CHECK(LobbyRules::Lets(true, SOMEBODY, true, true, membersOnly));
		CHECK(!LobbyRules::Lets(true, SOMEBODY, false, false, membersOnly));  // a stranger
		CHECK(!LobbyRules::Lets(false, SOMEBODY, true, true, membersOnly));   // we don't host
		CHECK(!LobbyRules::Lets(true, 0, true, true, membersOnly));           // no Steam account at all
	}
	CHECK(LobbyRules::Lets(true, SOMEBODY, false, true, false));
	CHECK(!LobbyRules::Lets(true, SOMEBODY, false, true, true));
}

TEST("lobby rules: a lobby without a game's mark is the current game's, and an old game only enters its own")
{
	CHECK(LobbyRules::SameGame("1.10.163", "1.10.163"));
	CHECK(!LobbyRules::SameGame("", "1.10.163"));
	CHECK(!LobbyRules::SameGame("1.10.984", "1.10.163"));
	CHECK(!LobbyRules::SameGame("nonsense", "1.10.163"));
	CHECK(LobbyRules::GameOf("") == GameCheck::TESTED);
	CHECK(LobbyRules::GameOf("1.10.984") == "1.10.984");
	CHECK(LobbyRules::GameOf("nonsense") == GameCheck::TESTED);
	// The player is told in their language, by the server's own refusal (Text::Reject reads it).
	CHECK(GameCheck::ReadRefusal(GameCheck::Refusal(LobbyRules::GameOf(""), "1.10.163")).has_value());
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
