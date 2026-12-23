// Games listed for anyone to find: what a listing says and how a hostile one is read (common/SessionListing.h), and the
// server's side of a listed game: strangers wait for the host's word, can't get past it, and can't build unless the host lets
// them (common/StrangerBook.h, Server::Options::listed).

#include "ServerFixture.h"

#include "JoinGuard.h"
#include "SessionListing.h"
#include "StrangerBook.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using Texts = std::map<std::string, std::string, std::less<>>;

	Texts TextsOf(const SessionListing::Listing& a_listing)
	{
		Texts out;
		for (auto& [key, text] : SessionListing::Write(a_listing)) {
			out[key] = text;
		}
		return out;
	}

	std::optional<SessionListing::Listing> ReadTexts(const Texts& a_texts)
	{
		return SessionListing::Read([&](std::string_view a_key) {
			const auto it = a_texts.find(a_key);
			return it != a_texts.end() ? it->second : std::string{};
		});
	}

	SessionListing::Listing Sample()
	{
		SessionListing::Listing listing;
		listing.name = "Minutemen, вечер";
		listing.players = 2;
		listing.maxPlayers = 4;
		listing.version = { 0, 36, 1 };
		listing.story = SessionListing::Story::kMiddle;
		listing.mods = true;
		listing.password = true;
		return listing;
	}
}

TEST("listing: what is written is read back, in the keys of a listing and no others")
{
	const auto texts = TextsOf(Sample());
	const auto read = ReadTexts(texts);
	REQUIRE(read);
	CHECK(*read == Sample());
	CHECK(texts.size() == 9u);  // a new key says something new of the host: it is to be thought about
	CHECK(ReadTexts(TextsOf({ .version = { 0, 36, 0 } })));
}

TEST("listing: whatever it is told, it writes only what can be read back")
{
	auto odd = Sample();
	odd.players = 900;
	odd.maxPlayers = 100000;
	odd.story = static_cast<SessionListing::Story>(77);
	odd.name = "  <font size='99'>\n" + std::string(500, 'x') + "\xFF\xE2\x80\xAE";
	const auto read = ReadTexts(TextsOf(odd));
	REQUIRE(read);
	CHECK(read->players == SessionListing::MAX_PLAYERS);
	CHECK(read->maxPlayers == SessionListing::MAX_PLAYERS);
	CHECK(read->story == SessionListing::Story::kFinished);
	CHECK(Name::Characters(read->name) <= SessionListing::MAX_NAME);
	CHECK(read->name.find('<') == std::string::npos);
	odd.players = 0;
	odd.maxPlayers = 0;
	const auto least = ReadTexts(TextsOf(odd));
	REQUIRE(least);
	CHECK(least->players == 1u);
	CHECK(least->maxPlayers == 1u);
	for (const std::string typed : { "", "   ", "<<>>", "\n\t" }) {
		CHECK(SessionListing::ListedName(typed) == SessionListing::DEFAULT_NAME);
	}
}

TEST("listing: a test listing is read only with its own word, and an ordinary one only without")
{
	const auto read = [](const auto& a_texts, std::string_view a_format) {
		return SessionListing::Read([&](std::string_view a_key) {
			const auto it = std::ranges::find_if(a_texts, [&](const auto& a_text) { return a_text.first == a_key; });
			return it == a_texts.end() ? std::string{} : it->second;
		}, a_format).has_value();
	};
	const auto plain = *SessionListing::FormatOf("");
	const auto one = *SessionListing::FormatOf("Rig1");
	const auto other = *SessionListing::FormatOf("rig1");
	for (const auto& written : { plain, one, other }) {
		for (const auto& asked : { plain, one, other }) {
			CHECK(read(SessionListing::Write({}, written), asked) == (written == asked));
		}
	}
	CHECK(plain == SessionListing::FORMAT);
	CHECK(SessionListing::FormatOf(std::string(SessionListing::MAX_TEST_WORD, 'a')));
	CHECK(!SessionListing::FormatOf(std::string(SessionListing::MAX_TEST_WORD + 1, 'a')));
	for (const auto* word : { "two words", "a-b", "\xC3\xA9" }) {
		CHECK(!SessionListing::FormatOf(word));
	}
}

TEST("listing: a hostile listing is dropped, whichever of its texts is odd")
{
	const auto with = [](std::string a_key, std::string a_text) {
		auto texts = TextsOf(Sample());
		texts[std::move(a_key)] = std::move(a_text);
		return ReadTexts(texts);
	};
	for (const auto& [key, text] : TextsOf(Sample())) {
		auto texts = TextsOf(Sample());
		texts.erase(key);
		CHECK(!ReadTexts(texts));  // one missing
	}
	const std::vector<std::string> noNumber{ "", " ", "-1", "+1", "1 ", " 1", "01", "0x1", "1.0", "one", "99999999999", "4294967297", std::string(100000, '1'), std::string("1\0", 2) };
	for (const auto key : { "players", "max", "protocol", "story", "mods", "password", "f4mp" }) {
		for (const auto& text : noNumber) {
			CHECK(!with(key, text));
		}
	}
	CHECK(!with("f4mp", "2"));
	CHECK(!with("players", "0"));
	CHECK(!with("players", "5"));  // more than fit
	CHECK(!with("max", "0"));
	CHECK(!with("max", "33"));
	CHECK(!with("protocol", "0"));
	CHECK(!with("protocol", "65536"));
	CHECK(!with("story", "5"));
	CHECK(!with("mods", "2"));
	CHECK(!with("password", "2"));
	for (const std::string version : { "0.36", "0.36.1.2", "v0.36.1", "0.36.1-beta", "0.036.1", "0.36.1 ", "0.36.9999999" }) {
		CHECK(!with("version", version));
	}
	for (const std::string& name : { std::string(33, 'x'), std::string(100000, 'x'), std::string{ "<b>x</b>" }, std::string{ "a\nb" }, std::string{ " x" }, std::string{ "x " },
			 std::string{ "a\xFF" }, std::string{ "a\xE2\x80\xAE" "b" }, std::string{ "a\xE2\x80\x8B" "b" }, std::string("a\0b", 3) }) {
		CHECK(!with("name", name));
	}
	CHECK(with("extra", "whatever"));  // a key we don't know is not looked at
}

TEST("listing: which games can be joined, and why another can't")
{
	using SessionListing::Standing;
	const VersionCheck::Version ours{ 0, 36, 1 };
	auto                        game = Sample();
	CHECK(SessionListing::Judge(game, ours) == Standing::kJoins);
	game.version = { 0, 36, 9 };
	CHECK(SessionListing::Judge(game, ours) == Standing::kJoins);  // the patch doesn't count
	game.players = 4;
	CHECK(SessionListing::Judge(game, ours) == Standing::kFull);
	game.version = { 0, 35, 9 };
	CHECK(SessionListing::Judge(game, ours) == Standing::kHostOlder);
	game.version = { 0, 37, 0 };
	CHECK(SessionListing::Judge(game, ours) == Standing::kHostNewer);
	game.version = ours;
	game.protocol = Protocol::HELLO_NUMBER - 1;
	CHECK(SessionListing::Judge(game, ours) == Standing::kHostOlder);
	game.protocol = Protocol::HELLO_NUMBER + 1;
	CHECK(SessionListing::Judge(game, ours) == Standing::kHostNewer);
}

TEST("listing: the list's order is always the same, each game stands in it once, and it has an end")
{
	const VersionCheck::Version ours{ 0, 36, 0 };
	const auto                  game = [](std::string a_name, std::uint32_t a_players, std::uint32_t a_minor = 36) {
		SessionListing::Listing listing;
		listing.name = std::move(a_name);
		listing.players = a_players;
		listing.version = { 0, a_minor, 0 };
		return listing;
	};
	std::vector<std::pair<std::uint64_t, SessionListing::Listing>> games{ { 1, game("old", 3, 35) }, { 2, game("full", 4) }, { 3, game("b", 1) }, { 4, game("a", 1) }, { 5, game("busy", 3) },
		{ 6, game("a", 1) }, { 3, game("again", 3) }, { 0, game("no number", 2) } };
	const auto ids = [&] {
		std::vector<std::uint64_t> out;
		for (const auto& found : SessionListing::Ordered(games, ours)) {
			out.push_back(found.id);
		}
		return out;
	};
	CHECK((ids() == std::vector<std::uint64_t>{ 5, 4, 6, 3, 2, 1 }));
	std::ranges::rotate(games, games.begin() + 1);
	CHECK((ids() == std::vector<std::uint64_t>{ 5, 4, 6, 3, 2, 1 }));
	for (std::uint64_t id = 100; id < 400; ++id) {
		games.push_back({ id, game("flood", 1) });
	}
	CHECK(ids().size() == SessionListing::MAX_FOUND);
}

TEST("listing: a search may be asked every few seconds, and only so often in a while")
{
	SessionListing::SearchPace pace;
	auto                       now = SessionListing::SearchPace::Clock::now();
	const auto                 start = now;
	CHECK(pace.Take(now));
	CHECK(!pace.Take(now + 4s));
	CHECK(pace.Wait(now + 4s) == 1s);
	for (std::size_t i = 1; i < SessionListing::SearchPace::BURST; ++i) {
		now += 5s;
		CHECK(pace.Take(now));
	}
	now += 5s;
	CHECK(!pace.Take(now));
	CHECK(!pace.Take(start + 5min - 1s));
	CHECK(pace.Take(start + 5min));
	CHECK(!pace.Take(start + 5min + 4s));
}

TEST("stranger book: a stranger turned away waits ten minutes, one turned away twice the whole run, one not answered a minute")
{
	using Ask = StrangerBook::Ask;
	StrangerBook book;
	const auto   now = StrangerBook::Clock::now();
	CHECK(book.MayAsk(7, now) == Ask::kMay);
	book.Unanswered(7, now);
	CHECK(book.MayAsk(7, now + 59s) == Ask::kUnanswered);
	CHECK(book.MayAsk(7, now + 60s) == Ask::kMay);
	CHECK(book.MayAsk(8, now) == Ask::kMay);  // another's is their own
	book.TurnedAway(7, now);
	CHECK(book.MayAsk(7, now + 10min - 1s) == Ask::kTurnedAway);
	CHECK(book.MayAsk(7, now + 10min) == Ask::kMay);
	book.TurnedAway(7, now + 10min);
	CHECK(book.MayAsk(7, now + 1000h) == Ask::kTurnedAway);
	// A flood of others who weren't answered doesn't make the book forget who was turned away.
	for (std::uint64_t who = 100; who < 100 + 2 * StrangerBook::MAX_ASKERS; ++who) {
		book.Unanswered(who, now + 11min);
	}
	CHECK(book.Askers() == StrangerBook::MAX_ASKERS);
	CHECK(book.MayAsk(7, now + 1000h) == Ask::kTurnedAway);
}

TEST("stranger book: seats are found by who and what they said, and the first given makes room")
{
	StrangerBook book;
	book.Give(5, 1, 0xA1, 3);
	REQUIRE(book.SeatOf(5, 1));
	CHECK(book.SeatOf(5, 1)->identity == 0xA1u);
	CHECK(book.SeatOf(5, 1)->player == 3u);
	CHECK(!book.SeatOf(5, 2));
	CHECK(!book.SeatOf(6, 1));
	CHECK(book.Knows(5));
	CHECK(!book.Knows(4));
	CHECK(!book.Knows(6));
	for (std::uint64_t who = 100; who < 100 + StrangerBook::MAX_SEATS; ++who) {
		book.Give(who, 0, who, 9);
	}
	CHECK(book.Seats() == StrangerBook::MAX_SEATS);
	CHECK(!book.SeatOf(5, 1));
	CHECK(book.SeatOf(100, 0));
}

namespace
{
	constexpr PeerId        HOST_PEER = 1;
	constexpr std::uint64_t HOST = 0x1111;
	constexpr std::uint64_t FRIEND = 0xF41E;    // a friend's game's identity
	constexpr std::uint64_t ACCOUNT_A = 0xAA01;  // made-up accounts, as the transport names them
	constexpr std::uint64_t ACCOUNT_B = 0xBB01;
	constexpr std::uint64_t ACCOUNT_F = 0xFF01;
	constexpr std::uint64_t ADDRESS_A = 0xADD1;  // made-up addresses' sources
	constexpr std::uint64_t ADDRESS_B = 0xADD2;

	Server::Options Listed(bool a_listed = true)
	{
		Server::Options options;
		options.hostIdentity = HOST;
		options.listed = a_listed;
		return options;
	}

	void JoinHost(Fixture& a_f)
	{
		a_f.fake->SetLocal(HOST_PEER);
		REQUIRE(a_f.Join(HOST_PEER, a_f.HostHello("Host")));
	}

	// a_peer connects over a transport that names accounts (Steam) and says hello.
	void Knock(Fixture& a_f, PeerId a_peer, std::uint64_t a_account, std::string a_name = "Someone", std::uint64_t a_identity = 0x5757)
	{
		a_f.fake->SetIdentity(a_peer, a_account);
		a_f.fake->Connect(a_peer);
		a_f.fake->Deliver(a_peer, Protocol::Encode(Fixture::MakeHello(std::move(a_name), a_identity)));
		REQUIRE(a_f.fake->Settle());
	}

	// The same over one that names addresses (UDP).
	void KnockFrom(Fixture& a_f, PeerId a_peer, std::uint64_t a_source, std::uint64_t a_identity)
	{
		a_f.fake->SetSource(a_peer, a_source);
		a_f.fake->Connect(a_peer);
		a_f.fake->Deliver(a_peer, Protocol::Encode(Fixture::MakeHello("Someone", a_identity)));
		REQUIRE(a_f.fake->Settle());
	}

	bool Got(Fixture& a_f, PeerId a_peer, MT a_type) { return a_f.fake->WaitFor(a_peer, Type(a_type), 0ms).has_value(); }

	std::string Refusal(Fixture& a_f, PeerId a_peer)
	{
		const auto packet = a_f.fake->WaitFor(a_peer, Type(MT::kReject), 0ms);
		const auto reject = packet ? Protocol::DecodeReject(*packet) : std::nullopt;
		return reject ? reject->reason : std::string{};
	}

	// Everyone the host's game was last told waits.
	std::vector<Protocol::HostInfo::Waiting> Waiting(Fixture& a_f)
	{
		std::vector<Protocol::HostInfo::Waiting> out;
		while (const auto packet = a_f.fake->WaitFor(HOST_PEER, Type(MT::kHostInfo), 0ms)) {
			if (const auto info = Protocol::DecodeHostInfo(*packet)) {
				out = info->waiting;
			}
		}
		return out;
	}

	void Answer(Fixture& a_f, Protocol::HostAction a_action, std::uint32_t a_id)
	{
		a_f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostCommand{ a_action, a_id }));
		REQUIRE(a_f.fake->Settle());
	}

	std::optional<Protocol::Welcome> Welcomed(Fixture& a_f, PeerId a_peer)
	{
		const auto packet = a_f.fake->WaitFor(a_peer, Type(MT::kWelcome), 0ms);
		return packet ? Protocol::DecodeWelcome(*packet) : std::nullopt;
	}

	// The host lets the one who waits in.
	Protocol::Welcome LetIn(Fixture& a_f, PeerId a_peer)
	{
		const auto waiting = Waiting(a_f);
		REQUIRE(waiting.size() == 1);
		Answer(a_f, Protocol::HostAction::kAdmit, waiting[0].id);
		const auto welcome = Welcomed(a_f, a_peer);
		REQUIRE(welcome);
		return *welcome;
	}

	void TurnAway(Fixture& a_f)
	{
		const auto waiting = Waiting(a_f);
		REQUIRE(waiting.size() == 1);
		Answer(a_f, Protocol::HostAction::kRefuse, waiting[0].id);
	}

	void Leave(Fixture& a_f, PeerId a_peer)
	{
		a_f.fake->Drop(a_peer);
		REQUIRE(a_f.fake->Settle());
	}

	Protocol::Welcome JoinFriend(Fixture& a_f, PeerId a_peer, std::uint64_t a_account = ACCOUNT_F, std::uint64_t a_identity = FRIEND)
	{
		a_f.fake->SetFriend(a_peer);
		a_f.fake->SetIdentity(a_peer, a_account);
		const auto welcome = a_f.Join(a_peer, Fixture::MakeHello("Friend", a_identity));
		REQUIRE(welcome);
		return *welcome;
	}
}

TEST("listed game: who is no friend of the host's waits for the host's word, a friend never does")
{
	Fixture f{ Listed() };
	JoinHost(f);
	CHECK(JoinFriend(f, 2).rules.mayBuild);
	CHECK(Waiting(f).empty());
	Knock(f, 3, ACCOUNT_A, "Newcomer");
	CHECK(Got(f, 3, MT::kJoinWait));
	CHECK(!Welcomed(f, 3));
	const auto welcome = LetIn(f, 3);
	CHECK(!welcome.rules.mayBuild);
	for (const auto& line : f.LogLines()) {
		CHECK(line.find("Newcomer") == std::string::npos);
	}
}

TEST("listed game: a transport that can't tell who a joiner is lets nobody past the host")
{
	Fixture f{ Listed() };
	JoinHost(f);
	Knock(f, 2, 0);
	CHECK(Got(f, 2, MT::kJoinWait));
	CHECK(!Welcomed(f, 2));
	// Let in, and back over a new connection: nothing says it is the same one, so the host is asked again.
	LetIn(f, 2);
	Leave(f, 2);
	Knock(f, 3, 0);
	CHECK(Got(f, 3, MT::kJoinWait));
	CHECK(!Welcomed(f, 3));
}

TEST("listed game: a game that isn't listed asks about nobody it didn't ask about before")
{
	Fixture f{ Listed(false) };
	JoinHost(f);
	Knock(f, 2, ACCOUNT_A);
	const auto welcome = Welcomed(f, 2);
	REQUIRE(welcome);
	CHECK(welcome->rules.mayBuild);
	CHECK(Waiting(f).empty());
}

TEST("listed game: with the host's game away nobody gets in, however they ask")
{
	Fixture f{ Listed() };
	Knock(f, 2, ACCOUNT_A);
	CHECK(Refusal(f, 2) == Protocol::REJECT_HOST_NOT_READY);
	JoinHost(f);
	JoinFriend(f, 3);
	Leave(f, HOST_PEER);
	Knock(f, 4, ACCOUNT_A);  // a friend is still in: the session goes on, but there is no one to ask
	CHECK(Refusal(f, 4) == Protocol::REJECT_HOST_NOT_READY);
	CHECK(!Welcomed(f, 4));
}

TEST("listed game: a stranger turned away can't ask again under another name or identity, and after the second time not in this run")
{
	Fixture f{ Listed() };
	f.HoldClock();
	JoinHost(f);
	Knock(f, 2, ACCOUNT_A, "First", 1);
	TurnAway(f);
	CHECK(Refusal(f, 2) == Protocol::REJECT_JOIN_REFUSED);
	Leave(f, 2);
	Waiting(f);
	Knock(f, 3, ACCOUNT_A, "Second", 2);
	CHECK(Refusal(f, 3) == Protocol::REJECT_JOIN_REFUSED);
	CHECK(Waiting(f).empty());
	Leave(f, 3);
	Knock(f, 4, ACCOUNT_B, "Other", 3);  // another stranger asks as ever
	CHECK(Got(f, 4, MT::kJoinWait));
	TurnAway(f);
	Leave(f, 4);
	f.Advance(10min);
	Knock(f, 5, ACCOUNT_A, "Third", 4);
	CHECK(Got(f, 5, MT::kJoinWait));
	TurnAway(f);
	Leave(f, 5);
	f.Advance(24h);
	Knock(f, 6, ACCOUNT_A, "Fourth", 5);
	CHECK(Refusal(f, 6) == Protocol::REJECT_JOIN_REFUSED);
	CHECK(Waiting(f).empty());
}

TEST("listed game: a stranger who isn't answered, or leaves while waiting, may ask again after a minute")
{
	Fixture f{ Listed() };
	f.HoldClock();
	JoinHost(f);
	Knock(f, 2, ACCOUNT_A);
	f.Advance(65s);
	const auto packet = f.fake->WaitFor(2, Type(MT::kReject));
	REQUIRE(packet);
	CHECK(Protocol::DecodeReject(*packet)->reason == Protocol::REJECT_JOIN_TIMEOUT);
	Leave(f, 2);
	Knock(f, 3, ACCOUNT_A);
	CHECK(Refusal(f, 3) == Protocol::REJECT_JOIN_TIMEOUT);
	Leave(f, 3);
	f.Advance(61s);
	Knock(f, 4, ACCOUNT_A);
	CHECK(Got(f, 4, MT::kJoinWait));
	Leave(f, 4);  // gone before the host said anything
	Knock(f, 5, ACCOUNT_A);
	CHECK(Refusal(f, 5) == Protocol::REJECT_JOIN_TIMEOUT);
	CHECK(Waiting(f).empty());
}

TEST("listed game: a second connection asks the host nothing while the first waits")
{
	Fixture f{ Listed() };
	JoinHost(f);
	KnockFrom(f, 2, ADDRESS_A, 1);
	KnockFrom(f, 3, ADDRESS_A, 2);
	CHECK(Refusal(f, 3) == Protocol::REJECT_JOIN_TIMEOUT);
	CHECK(Waiting(f).size() == 1u);
	KnockFrom(f, 4, ADDRESS_B, 1);
	CHECK(Waiting(f).size() == 2u);
}

TEST("listed game: a stranger is who their connection says they are, whatever their game says")
{
	Fixture    f{ Listed() };
	JoinHost(f);
	const auto friendIn = JoinFriend(f, 2);
	Knock(f, 3, ACCOUNT_A, "Friend", FRIEND);
	CHECK(Got(f, 3, MT::kJoinWait));
	const auto stranger = LetIn(f, 3);
	CHECK(stranger.playerId != friendIn.playerId);
	CHECK(!f.fake->Disconnected(2));
	// Nor by saying hello again, once in.
	f.fake->Deliver(3, Protocol::Encode(Fixture::MakeHello("Friend", FRIEND)));
	REQUIRE(f.fake->Settle());
	const auto again = Welcomed(f, 3);
	REQUIRE(again);
	CHECK(again->playerId == stranger.playerId);
	CHECK(!again->rules.mayBuild);
	CHECK(!f.fake->Disconnected(2));
	// Nor once the friend is away; who comes back to their own number.
	Leave(f, 2);
	f.fake->Deliver(3, Protocol::Encode(Fixture::MakeHello("Friend", FRIEND)));
	REQUIRE(f.fake->Settle());
	CHECK(Welcomed(f, 3)->playerId == stranger.playerId);
	CHECK(JoinFriend(f, 4).playerId == friendIn.playerId);
	CHECK(!f.fake->Disconnected(3));
}

TEST("listed game: a stranger let in comes back without asking, by their account, whatever their game says; one kicked doesn't")
{
	Fixture f{ Listed() };
	JoinHost(f);
	Knock(f, 2, ACCOUNT_A, "One", 1);
	const auto first = LetIn(f, 2);
	Leave(f, 2);
	Knock(f, 3, ACCOUNT_A, "Two", 2);
	const auto back = Welcomed(f, 3);
	REQUIRE(back);
	CHECK(back->playerId == first.playerId);
	CHECK(!back->rules.mayBuild);
	Answer(f, Protocol::HostAction::kKick, back->playerId);
	Leave(f, 3);
	Knock(f, 4, ACCOUNT_A, "Three", 3);
	CHECK(Refusal(f, 4) == Protocol::REJECT_JOIN_REFUSED);
	CHECK(!Welcomed(f, 4));
	// Another account that says the same is no one the host let in.
	Knock(f, 5, ACCOUNT_B, "One", 1);
	CHECK(Got(f, 5, MT::kJoinWait));
	CHECK(!Welcomed(f, 5));
}

TEST("listed game: by address too, who was let in comes back from there alone")
{
	Fixture f{ Listed() };
	JoinHost(f);
	KnockFrom(f, 2, ADDRESS_A, 1);
	const auto first = LetIn(f, 2);
	Leave(f, 2);
	KnockFrom(f, 3, ADDRESS_B, 1);
	CHECK(Got(f, 3, MT::kJoinWait));
	CHECK(!Welcomed(f, 3));
	KnockFrom(f, 4, ADDRESS_A, 1);
	const auto back = Welcomed(f, 4);
	REQUIRE(back);
	CHECK(back->playerId == first.playerId);
	KnockFrom(f, 5, ADDRESS_A, 0);  // the same address, and nothing said: not known to be the same one
	CHECK(!Welcomed(f, 5));
}

TEST("listed game: two at one address, one of them let in before: hello again makes a stranger neither the other nor someone new")
{
	Fixture f{ Listed(false) };
	JoinHost(f);
	KnockFrom(f, 2, ADDRESS_A, 9);
	const auto guest = Welcomed(f, 2);
	REQUIRE(guest);
	f.server.SetListed(true);
	REQUIRE(f.LoggedSoon("listed for anyone to find"));
	KnockFrom(f, 3, ADDRESS_A, 1);
	const auto stranger = LetIn(f, 3);
	for (const std::uint64_t said : { 9, 2 }) {
		f.fake->Deliver(3, Protocol::Encode(Fixture::MakeHello("Someone", said)));
		REQUIRE(f.fake->Settle());
		const auto again = Welcomed(f, 3);
		REQUIRE(again);
		CHECK(again->playerId == stranger.playerId);
		CHECK(!again->rules.mayBuild);
		CHECK(!f.fake->Disconnected(2));
	}
	CHECK(Waiting(f).empty());
}

TEST("listed game: a stranger who said several identities is kicked under all of them")
{
	Fixture f{ Listed() };
	JoinHost(f);
	KnockFrom(f, 2, ADDRESS_A, 1);
	const auto welcome = LetIn(f, 2);
	f.fake->Deliver(2, Protocol::Encode(Fixture::MakeHello("Someone", 2)));
	REQUIRE(f.fake->Settle());
	REQUIRE(Welcomed(f, 2));
	Answer(f, Protocol::HostAction::kKick, welcome.playerId);
	Leave(f, 2);
	for (const PeerId peer : { 3, 4 }) {  // as they came first, and as they said again
		KnockFrom(f, peer, ADDRESS_A, peer - 2);
		CHECK(Refusal(f, peer) == Protocol::REJECT_JOIN_REFUSED);
		CHECK(!Welcomed(f, peer));
		Leave(f, peer);
	}
}

TEST("listed game: listing changes as the game runs: who was in stays as they are, and a stranger stays one for the run")
{
	Fixture f{ Listed(false) };
	JoinHost(f);
	Knock(f, 2, ACCOUNT_B, "Guest", 9);  // invited, no friend, before the game was listed
	const auto guest = Welcomed(f, 2);
	REQUIRE(guest);
	f.server.SetListed(true);
	REQUIRE(f.LoggedSoon("listed for anyone to find"));
	Leave(f, 2);
	Knock(f, 3, ACCOUNT_B, "Guest", 9);
	const auto back = Welcomed(f, 3);
	REQUIRE(back);
	CHECK(back->playerId == guest->playerId);
	CHECK(back->rules.mayBuild);
	Knock(f, 4, ACCOUNT_A);
	CHECK(!LetIn(f, 4).rules.mayBuild);
	f.server.SetListed(false);
	REQUIRE(f.LoggedSoon("no longer listed"));
	Knock(f, 8, 0xCC01, "Latecomer", 80);  // found it while it was listed, and asks only now
	CHECK(Got(f, 8, MT::kJoinWait));
	CHECK(!Welcomed(f, 8));
	Leave(f, 8);
	JoinFriend(f, 9);
	Leave(f, 9);
	Leave(f, 4);
	Knock(f, 5, ACCOUNT_A, "New name", 77);
	const auto still = Welcomed(f, 5);
	REQUIRE(still);
	CHECK(!still->rules.mayBuild);
	Answer(f, Protocol::HostAction::kKick, still->playerId);
	Leave(f, 5);
	Knock(f, 6, ACCOUNT_A, "Newer name", 78);
	CHECK(Refusal(f, 6) == Protocol::REJECT_JOIN_REFUSED);
}

TEST("listed game: a game can't be listed where no connection tells the host's friends from strangers")
{
	Fixture f{ Listed(), false };  // from the start...
	JoinHost(f);
	CHECK(f.Logged("can't be listed"));
	CHECK(!f.server.Listed());
	Knock(f, 2, ACCOUNT_A);
	CHECK(Welcomed(f, 2));  // an ordinary game, as before
	f.server.SetListed(true);  // ...or as it runs
	const auto deadline = std::chrono::steady_clock::now() + 30s;
	while (f.LoggedTimes("can't be listed") < 2 && std::chrono::steady_clock::now() < deadline) {
		std::this_thread::sleep_for(5ms);
	}
	CHECK(f.LoggedTimes("can't be listed") == 2);
	CHECK(!f.server.Listed());
}

TEST("listed game: the server says the game may be shown only while strangers are asked about, and not from the moment it is to end")
{
	Fixture f{ Listed(false) };
	CHECK(!f.server.Listed());
	f.server.SetListed(true);
	REQUIRE(f.LoggedSoon("listed for anyone to find"));
	const auto deadline = std::chrono::steady_clock::now() + 30s;
	while (!f.server.Listed() && std::chrono::steady_clock::now() < deadline) {
		std::this_thread::sleep_for(5ms);
	}
	CHECK(f.server.Listed());
	f.server.SetListed(false);
	CHECK(!f.server.Listed());

	Fixture stopped{ Listed() };
	CHECK(stopped.server.Listed());
	stopped.server.Stop();
	CHECK(!stopped.server.Listed());
}

TEST("listed game: one account's connections are limited after the listing has ended too")
{
	Fixture f{ Listed() };
	JoinHost(f);
	f.server.SetListed(false);
	REQUIRE(f.LoggedSoon("no longer listed"));
	for (const PeerId peer : { 2, 3, 4 }) {
		f.fake->SetIdentity(peer, ACCOUNT_A);
		f.fake->Connect(peer);
	}
	REQUIRE(f.fake->Settle());
	CHECK(!f.fake->Disconnected(2));
	CHECK(!f.fake->Disconnected(3));
	CHECK(f.fake->Disconnected(4));
}

TEST("listed game: a locked session takes no stranger, nor asks the host")
{
	Fixture f{ Listed() };
	JoinHost(f);
	Answer(f, Protocol::HostAction::kLock, 0);
	Waiting(f);
	Knock(f, 2, ACCOUNT_A);
	CHECK(Refusal(f, 2) == Protocol::REJECT_LOCKED);
	CHECK(Waiting(f).empty());
}

TEST("listed game: four players, and the host isn't asked about a fifth; a stranger let in counts as anyone")
{
	Fixture f{ Listed() };
	JoinHost(f);
	JoinFriend(f, 2);
	Knock(f, 3, ACCOUNT_A);
	LetIn(f, 3);
	Knock(f, 4, ACCOUNT_B);
	LetIn(f, 4);
	Waiting(f);
	Knock(f, 5, 0xCC01);
	CHECK(Refusal(f, 5) == "Server is full");
	CHECK(Waiting(f).empty());
	Leave(f, 3);
	Knock(f, 6, 0xCC01);
	CHECK(Got(f, 6, MT::kJoinWait));
}

TEST("listed game: a stranger's wrong passwords make them wait longer each time, by their account; a friend's don't")
{
	auto options = Listed();
	options.password = "hunter2";
	Fixture f{ options };
	f.HoldClock();
	JoinHost(f);
	const auto guess = [&](PeerId a_peer, std::uint64_t a_account, std::string a_password) {
		f.fake->SetIdentity(a_peer, a_account);
		f.fake->Connect(a_peer);
		auto hello = Fixture::MakeHello("Someone", a_peer);
		hello.password = std::move(a_password);
		f.fake->Deliver(a_peer, Protocol::Encode(hello));
		REQUIRE(f.fake->Settle());
		const auto refusal = Refusal(f, a_peer);
		return refusal;
	};
	CHECK(guess(2, ACCOUNT_A, "wrong") == "Wrong password");
	Leave(f, 2);
	CHECK(guess(3, ACCOUNT_A, "hunter2") == Protocol::REJECT_TOO_MANY);
	Leave(f, 3);
	f.Advance(1s);
	CHECK(guess(4, ACCOUNT_A, "wrong") == "Wrong password");
	Leave(f, 4);
	f.Advance(1s);
	CHECK(guess(5, ACCOUNT_A, "hunter2") == Protocol::REJECT_TOO_MANY);  // two seconds now
	Leave(f, 5);
	f.Advance(1s);
	CHECK(guess(6, ACCOUNT_A, "hunter2").empty());
	CHECK(Got(f, 6, MT::kJoinWait));  // the password alone is not the host's word
	CHECK(!Welcomed(f, 6));
	for (PeerId peer = 20; peer < 24; ++peer) {
		f.fake->SetFriend(peer);
		CHECK(guess(peer, ACCOUNT_F, "wrong") == "Wrong password");
		Leave(f, peer);
	}
	for (const auto& line : f.LogLines()) {
		CHECK(line.find("hunter2") == std::string::npos);
	}
}

TEST("listed game: one account that isn't let in holds two connections at most, and connects so often a minute; a friend and a game that isn't listed have no such limit")
{
	for (const bool listed : { true, false }) {
		for (const bool isFriend : { false, true }) {
			Fixture f{ Listed(listed) };
			f.HoldClock();
			JoinHost(f);
			const auto limited = listed && !isFriend;
			const auto connect = [&](PeerId a_peer, std::uint64_t a_account) {
				if (isFriend) {
					f.fake->SetFriend(a_peer);
				}
				f.fake->SetIdentity(a_peer, a_account);
				f.fake->Connect(a_peer);  // and says nothing
				REQUIRE(f.fake->Settle());
				return !f.fake->Disconnected(a_peer);
			};
			CHECK(connect(2, ACCOUNT_A));
			CHECK(connect(3, ACCOUNT_A));
			CHECK(connect(4, ACCOUNT_A) == !limited);
			CHECK(connect(5, ACCOUNT_B));  // another's are their own
			for (const PeerId peer : { 2, 3, 4, 5 }) {
				Leave(f, peer);
			}
			int let = 2;
			for (PeerId peer = 10; peer < 40; ++peer) {
				let += connect(peer, ACCOUNT_A);
				Leave(f, peer);
			}
			CHECK(let == (limited ? JoinGuard::MAX_CONNECTS : 32));
		}
	}
}

TEST("listed game: a stranger's ban holds by what their game said too, listed or no longer")
{
	Fixture f{ Listed() };
	JoinHost(f);
	Knock(f, 2, ACCOUNT_A, "Someone", 0x77);
	const auto welcome = LetIn(f, 2);
	Answer(f, Protocol::HostAction::kBan, welcome.playerId);
	Leave(f, 2);
	Knock(f, 3, ACCOUNT_A, "Someone else", 0x78);
	CHECK(Refusal(f, 3) == Protocol::REJECT_BANNED);
	Knock(f, 4, ACCOUNT_B, "Another account", 0x77);
	CHECK(Refusal(f, 4) == Protocol::REJECT_BANNED);
	f.server.SetListed(false);
	REQUIRE(f.LoggedSoon("no longer listed"));
	Knock(f, 5, ACCOUNT_B, "Another account", 0x77);
	CHECK(Refusal(f, 5) == Protocol::REJECT_BANNED);
}

namespace
{
	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t LAMP = 0x000560DF;

	Protocol::WorkshopItem Piece(std::uint32_t a_ref, std::uint8_t a_op = Protocol::WorkshopOp::kPlaced)
	{
		Protocol::WorkshopItem item;
		item.op = a_op;
		item.refId = a_ref;
		item.base = LAMP;
		item.workshop = BENCH;
		return item;
	}
}

TEST("listed game: a stranger builds nothing, asks nothing of the host's workshop and scraps nothing of the world; the server refuses it")
{
	namespace Op = Protocol::WorkshopRequestOp;
	for (const bool allowed : { false, true }) {
		auto options = Listed();
		options.strangersBuild = allowed;
		Fixture f{ options };
		JoinHost(f);
		JoinFriend(f, 2);
		Knock(f, 3, ACCOUNT_A);
		CHECK(LetIn(f, 3).rules.mayBuild == allowed);
		Clear(f, { HOST_PEER, 2, 3 });
		const auto places = allowed ? 1u : 0u;

		f.fake->Deliver(3, Protocol::Encode(Piece(0xFF000100), MT::kReportWorkshopItem));
		f.fake->Deliver(3, Protocol::Encode(Piece(0x00012345, Protocol::WorkshopOp::kScrapped), MT::kReportWorkshopItem));
		Sync(f, 3);
		CHECK(Count(Received(f, HOST_PEER), MT::kWorkshopItem) == 2 * places);
		CHECK(Count(Received(f, 2), MT::kWorkshopItem) == 2 * places);

		const std::vector<std::uint8_t> ops{ Op::kBuild, Op::kWire, Op::kScrap, Op::kStore, Op::kMove, Op::kRepair, Op::kAssign, Op::kSupplyLine, Op::kTransfer };
		std::uint32_t                   seq = 0;
		for (const auto op : ops) {
			Protocol::WorkshopRequest request{ 0, ++seq, op, BENCH, op == Op::kBuild ? LAMP : 0, { 1.0f, 2.0f, 3.0f }, {}, 1.0f, 0, 0 };
			if (op == Op::kWire) {
				request.wireFrom = 0xFF000201;
				request.wireTo = 0xFF000202;
			}
			if (op != Op::kBuild && op != Op::kWire) {
				request.target = op == Op::kSupplyLine || op == Op::kTransfer ? 0x0001F229 : 0xFF000203;
			}
			if (op == Op::kAssign || op == Op::kSupplyLine || op == Op::kTransfer) {
				request.settler = 0x0001A4D7;
			}
			const auto packet = Protocol::Encode(request, MT::kReportWorkshopRequest);
			REQUIRE(Protocol::DecodeWorkshopRequest(packet));
			f.fake->Deliver(3, packet);
		}
		const auto answers = Decoded(Received(f, 3), MT::kWorkshopAnswer, Protocol::DecodeWorkshopAnswer);
		const auto asked = Count(Received(f, HOST_PEER), MT::kWorkshopRequest);
		CHECK(asked == (allowed ? ops.size() : 0u));
		REQUIRE(answers.size() == (allowed ? 0u : ops.size()));
		for (const auto& answer : answers) {
			CHECK(answer.why == Protocol::WorkshopAnswer::Why::kNotAllowed);
		}
		// A friend builds as ever, beside them.
		f.fake->Deliver(2, Protocol::Encode(Piece(0xFF000300), MT::kReportWorkshopItem));
		Sync(f, 2);
		CHECK(Count(Received(f, HOST_PEER), MT::kWorkshopItem) == 1u);
		CHECK(f.LoggedTimes("'s building, as a stranger") == (allowed ? 0u : 1u));  // said once, not for each piece
	}
}

TEST("listed game: what a stranger's game says of its own pieces goes to nobody")
{
	Fixture f{ Listed() };
	JoinHost(f);
	Knock(f, 2, ACCOUNT_A);
	LetIn(f, 2);
	Clear(f, { HOST_PEER, 2 });
	Protocol::PowerStates power;
	power.entries.push_back({});
	power.entries.back().refId = 0xFF000100;
	f.fake->Deliver(2, Protocol::Encode(power, MT::kReportWorkshopPower));
	f.fake->Deliver(2, Protocol::Encode(Protocol::RackWeapons{}, MT::kReportRackWeapons));
	Sync(f, 2);
	const auto got = Received(f, HOST_PEER);
	CHECK(Count(got, MT::kWorkshopPower) == 0u);
	CHECK(Count(got, MT::kRackWeapons) == 0u);
}

TEST("listed game: the storage the host's game keeps is closed to a stranger: nothing seen, nothing taken, nothing put in")
{
	constexpr std::uint32_t CHEST = 0x0001A2B3;
	constexpr std::uint32_t STIMPAK = 0x00023736;
	for (const bool allowed : { false, true }) {
		auto options = Listed();
		options.rules.sharedStorage = true;
		options.strangersBuild = allowed;
		Fixture f{ options };
		JoinHost(f);
		Knock(f, 2, ACCOUNT_A);
		LetIn(f, 2);
		f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::StorageListing{ CHEST, 0, { { STIMPAK, 5 } } }, MT::kReportStorage));
		Sync(f, HOST_PEER);
		std::uint32_t asked = 0;
		for (const auto& caught : Decoded(Received(f, 2), MT::kStorageCaughtUp, [](auto a_data) { return Protocol::DecodeStorageCaughtUp(a_data); })) {
			asked = caught.asked;
		}
		Protocol::StorageSettle settle;
		settle.asked = asked;
		f.fake->Deliver(2, Protocol::Encode(settle));
		f.fake->Deliver(2, Protocol::Encode(Protocol::StorageView{ CHEST, true }));
		f.fake->Deliver(2, Protocol::Encode(Protocol::ContainerChange{ CHEST, STIMPAK, -1 }, MT::kReportContainer));
		f.fake->Deliver(2, Protocol::Encode(Protocol::ContainerChange{ CHEST, STIMPAK, 1 }, MT::kReportContainer));
		const auto got = Received(f, 2);
		CHECK(Count(got, MT::kStorageContents) == (allowed ? 1u : 0u));
		CHECK(Count(got, MT::kStorageRefused) == (allowed ? 0u : 3u));
		CHECK(Count(Received(f, HOST_PEER), MT::kContainerChanged) == (allowed ? 2u : 0u));
	}
}
