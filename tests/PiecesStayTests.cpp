// A built piece that stands in its builder's game stands for everyone else too: the real server, with players who build,
// move and scrap, and what each of the others is told, message by message. A piece that is gone for a moment counts as
// gone: every spot that stands is looked at after each message, not only at the end.

#include "ServerFixture.h"

#include <algorithm>
#include <map>
#include <set>

namespace
{
	using namespace TestServer;
	using Protocol::WorkshopAnswer;
	using Protocol::WorkshopItem;
	using Protocol::WorkshopRequest;
	using Packets = std::vector<std::vector<std::uint8_t>>;
	using Key = std::pair<std::uint32_t, std::uint32_t>;
	namespace Op = Protocol::WorkshopOp;

	constexpr std::uint64_t HOST_ID = 0x0000'A11C'E000'0001;
	constexpr std::uint64_t FRIEND_ID = 0x0000'B0B0'0000'0002;
	constexpr std::uint64_t HOST_NEW = 0xA11C'E000'0000'000B, HOST_OLD = 0xA11C'E000'0000'000A;
	constexpr std::uint64_t FRIEND_NEW = 0xB0B0'0000'0000'000B, FRIEND_OLD = 0xB0B0'0000'0000'000A;
	constexpr PeerId        HOST = 1, FRIEND = 2, THIRD = 3, LATE = 4;
	constexpr std::uint32_t BENCH = 0x0002'50FE;
	constexpr std::uint32_t WALL = 0x0001'F2A1;
	constexpr std::uint32_t FIRST = 0xFF00'0800;

	Server::Options Hosted(const std::string& a_file = {})
	{
		Server::Options options;
		options.hostIdentity = HOST_ID;
		options.sessionFile = a_file;
		return options;
	}

	MT TypeOf(const std::vector<std::uint8_t>& a_packet) { return Protocol::PeekType(a_packet).value_or(MT{}); }

	// What the server has one player's game show: where each piece stands, and the spots that emptied, if only for a moment.
	struct Shown
	{
		std::map<Key, WorkshopItem> pieces;
		std::multiset<float>        emptied;

		std::size_t At(float a_x) const
		{
			return static_cast<std::size_t>(std::ranges::count_if(pieces, [&](const auto& a_piece) { return a_piece.second.position[0] == a_x; }));
		}
		void Hear(const WorkshopItem& a_item)
		{
			const Key key{ a_item.playerId, a_item.refId };
			const auto it = pieces.find(key);
			const auto was = it != pieces.end() ? std::optional<float>{ it->second.position[0] } : std::nullopt;
			if (a_item.op == Op::kPlaced) {
				pieces[key] = a_item;
			} else {
				pieces.erase(key);
			}
			if (was && At(*was) == 0) {
				emptied.insert(*was);
			}
		}
		void Take(const Packets& a_packets)
		{
			for (const auto& packet : a_packets) {
				if (TypeOf(packet) == MT::kWorkshopItem) {
					const auto item = Protocol::DecodeWorkshopItem(packet);
					REQUIRE(item);
					Hear(*item);
				} else if (TypeOf(packet) == MT::kWorkshopItems) {
					const auto items = Protocol::DecodeWorkshopItems(packet);
					REQUIRE(items);
					for (const auto& item : *items) {
						Hear(item);
					}
				}
			}
		}
	};

	// A player: the world their game holds, and what it is shown of the others' building.
	struct Player
	{
		Fixture&                              f;
		PeerId                                peer;
		std::uint64_t                         character;
		std::map<std::uint32_t, WorkshopItem> world{};
		Shown                                 shown{};
		std::size_t                           saidGone = 0;

		void Join(std::string a_name, std::uint64_t a_identity, bool a_local = false)
		{
			if (a_local) {
				f.fake->SetLocal(peer);
			}
			JoinAs(f, peer, std::move(a_name), a_identity);
		}
		// Their record: whose world it is.
		void Record() { f.fake->Deliver(peer, Protocol::Encode(Protocol::DropRecord{ .character = character })); }
		void Report(const WorkshopItem& a_item) { f.fake->Deliver(peer, Protocol::Encode(a_item, MT::kReportWorkshopItem)); }
		void Place(std::uint32_t a_ref, float a_x)
		{
			WorkshopItem item;
			item.refId = a_ref;
			item.base = WALL;
			item.workshop = BENCH;
			item.position[0] = a_x;
			world[a_ref] = item;
			Report(item);
		}
		void Scrap(std::uint32_t a_ref)
		{
			auto item = world.at(a_ref);
			item.op = Op::kScrapped;
			world.erase(a_ref);
			Report(item);
		}
		// What came in: shown, and what the session keeps as theirs looked for in their world, what it lacks said to be gone.
		void Hear()
		{
			for (int round = 0; round < 2; ++round) {
				const auto packets = Received(f, peer);
				shown.Take(packets);
				for (const auto& packet : packets) {
					if (TypeOf(packet) != MT::kOwnWorkshopItems) {
						continue;
					}
					const auto kept = Protocol::DecodeWorkshopItems(packet);
					REQUIRE(kept);
					std::vector<WorkshopItem> gone;
					for (auto item : *kept) {
						const auto it = world.find(item.refId);
						if (it == world.end() || it->second.base != item.base) {
							item.op = Op::kScrapped;
							gone.push_back(item);
						}
					}
					if (!gone.empty()) {
						saidGone += gone.size();
						f.fake->Deliver(peer, Protocol::Encode(gone, MT::kReportWorkshopGone));
					}
				}
			}
		}
	};

	std::set<float> Spots(const std::map<std::uint32_t, WorkshopItem>& a_world)
	{
		std::set<float> out;
		for (const auto& [ref, item] : a_world) {
			out.insert(item.position[0]);
		}
		return out;
	}
	std::multiset<float> Spots(const Shown& a_shown)
	{
		std::multiset<float> out;
		for (const auto& [key, item] : a_shown.pieces) {
			out.insert(item.position[0]);
		}
		return out;
	}
	// a_who is shown exactly what stands in a_builder's world, each piece once.
	bool Same(const Player& a_who, const Player& a_builder)
	{
		const auto stands = Spots(a_builder.world);
		return Spots(a_who.shown) == std::multiset<float>(stands.begin(), stands.end());
	}
	void Minutes(Fixture& a_f, std::initializer_list<Player*> a_players, int a_minutes)
	{
		for (int i = 0; i < a_minutes * 4; ++i) {
			a_f.Advance(std::chrono::seconds(15));
			for (auto* player : a_players) {
				player->Hear();
			}
		}
	}
}

TEST("pieces stay: two new characters with no kept session, the host builds and then the friend does, before and after their records")
{
	for (const bool recordFirst : { true, false }) {
		Fixture f{ Hosted() };
		Player  host{ f, HOST, HOST_NEW }, bob{ f, FRIEND, FRIEND_NEW };
		host.Join("Host", HOST_ID, true);
		bob.Join("Bob", FRIEND_ID);
		if (recordFirst) {
			host.Record();
			bob.Record();
		}
		for (std::uint32_t i = 0; i < 5; ++i) {
			host.Place(FIRST + i, 100.0f * static_cast<float>(i + 1));
		}
		host.Record();
		host.Hear();
		bob.Hear();
		CHECK(Same(bob, host));
		// Two new games number what they build alike: the friend's pieces have the host's reference IDs.
		for (std::uint32_t i = 0; i < 5; ++i) {
			bob.Place(FIRST + i, 5000.0f + 100.0f * static_cast<float>(i));
		}
		bob.Record();
		Minutes(f, { &host, &bob }, 3);
		CHECK(Same(bob, host));
		CHECK(Same(host, bob));
		CHECK(bob.shown.emptied.empty());
		CHECK(host.shown.emptied.empty());
		CHECK(host.saidGone + bob.saidGone == 0);
	}
}

TEST("pieces stay: new characters in a session kept from older ones of the same players, whose pieces have the same reference IDs")
{
	TempSessionFile file;
	{
		Fixture f{ Hosted(file.path.string()) };
		Player  host{ f, HOST, HOST_OLD }, bob{ f, FRIEND, FRIEND_OLD };
		host.Join("Host", HOST_ID, true);
		bob.Join("Bob", FRIEND_ID);
		host.Record();
		bob.Record();
		for (std::uint32_t i = 0; i < 5; ++i) {
			host.Place(FIRST + i, 10000.0f + 100.0f * static_cast<float>(i));
			bob.Place(FIRST + i, 20000.0f + 100.0f * static_cast<float>(i));
		}
		host.Hear();
		bob.Hear();
	}
	Fixture f{ Hosted(file.path.string()) };
	Player  host{ f, HOST, HOST_NEW }, bob{ f, FRIEND, FRIEND_NEW }, carol{ f, THIRD, 0xC0 };
	host.Join("Host", HOST_ID, true);
	bob.Join("Bob", FRIEND_ID);
	carol.Join("Carol", 0xC0C0);
	for (auto* player : { &host, &bob, &carol }) {
		player->Record();
		player->Hear();
	}
	CHECK(carol.shown.pieces.size() == 10);  // the older characters' building
	for (std::uint32_t i = 0; i < 5; ++i) {
		host.Place(FIRST + i, 100.0f * static_cast<float>(i + 1));
		bob.Place(FIRST + i, 5000.0f + 100.0f * static_cast<float>(i));
	}
	Minutes(f, { &host, &bob, &carol }, 3);
	for (std::uint32_t i = 0; i < 5; ++i) {
		const auto step = 100.0f * static_cast<float>(i);
		CHECK(bob.shown.At(100.0f + step) == 1);
		CHECK(host.shown.At(5000.0f + step) == 1);
		CHECK(carol.shown.At(100.0f + step) == 1);
		CHECK(carol.shown.At(5000.0f + step) == 1);
		CHECK(carol.shown.At(10000.0f + step) == 1);
		CHECK(carol.shown.At(20000.0f + step) == 1);
	}
	CHECK(bob.shown.emptied.empty());
	CHECK(host.shown.emptied.empty());
	CHECK(carol.shown.emptied.empty());
}

TEST("pieces stay: a new character's first piece, reported before their record, takes no older character's piece away")
{
	TempSessionFile file;
	{
		Fixture f{ Hosted(file.path.string()) };
		Player  host{ f, HOST, HOST_OLD };
		host.Join("Host", HOST_ID, true);
		host.Record();
		host.Place(FIRST, 10000.0f);
		host.Hear();
	}
	Fixture f{ Hosted(file.path.string()) };
	Player  host{ f, HOST, HOST_NEW }, bob{ f, FRIEND, FRIEND_NEW };
	host.Join("Host", HOST_ID, true);
	bob.Join("Bob", FRIEND_ID);
	bob.Hear();
	CHECK(bob.shown.At(10000.0f) == 1);
	host.Place(FIRST, 100.0f);
	host.Record();
	Minutes(f, { &host, &bob }, 1);
	CHECK(bob.shown.At(100.0f) == 1);
	CHECK(bob.shown.At(10000.0f) == 1);
	CHECK(bob.shown.emptied.empty());
}

TEST("pieces stay: many placed quickly, each reported twice, some moved right away")
{
	Fixture f{ Hosted() };
	Player  host{ f, HOST, HOST_NEW }, bob{ f, FRIEND, FRIEND_NEW };
	host.Join("Host", HOST_ID, true);
	bob.Join("Bob", FRIEND_ID);
	host.Record();
	bob.Record();
	std::set<float> moved;
	for (std::uint32_t i = 0; i < 300; ++i) {
		const auto x = 10.0f * static_cast<float>(i + 1);
		host.Place(FIRST + i, x);
		host.Place(FIRST + i, x);
		if (i % 3 == 0) {
			host.Place(FIRST + i, x + 5.0f);
			moved.insert(x);
		}
		if (i % 20 == 19) {  // the pace a game sends at: a few hundred a second
			Sync(f, HOST);
			f.Advance(std::chrono::milliseconds(200));
		}
	}
	Minutes(f, { &host, &bob }, 3);
	CHECK(Same(bob, host));
	CHECK((bob.shown.emptied == std::multiset<float>(moved.begin(), moved.end())));  // only where one was moved from
}

TEST("pieces stay: a piece built under the reference ID of one scrapped just before, again and again")
{
	Fixture f{ Hosted() };
	Player  host{ f, HOST, HOST_NEW }, bob{ f, FRIEND, FRIEND_NEW };
	host.Join("Host", HOST_ID, true);
	bob.Join("Bob", FRIEND_ID);
	host.Record();
	bob.Record();
	host.Place(FIRST, 100.0f);
	for (int i = 1; i <= 10; ++i) {
		host.Scrap(FIRST);
		host.Place(FIRST, 100.0f + static_cast<float>(i));
	}
	Minutes(f, { &host, &bob }, 3);
	CHECK(Same(bob, host));
	CHECK(bob.shown.At(110.0f) == 1);
	CHECK(bob.shown.emptied.count(110.0f) == 0);
}

TEST("pieces stay: the host's answer to an older list, late, takes away nothing they built since")
{
	for (const bool sameId : { false, true }) {
		Fixture f{ Hosted() };
		Player  host{ f, HOST, HOST_NEW }, bob{ f, FRIEND, FRIEND_NEW };
		host.Join("Host", HOST_ID, true);
		bob.Join("Bob", FRIEND_ID);
		host.Record();
		bob.Record();
		host.Place(FIRST, 100.0f);
		Sync(f, HOST);
		auto gone = host.world.at(FIRST);  // worked out while the first piece was away ...
		gone.op = Op::kScrapped;
		host.Scrap(FIRST);
		host.Place(sameId ? FIRST : FIRST + 1, 200.0f);
		f.fake->Deliver(HOST, Protocol::Encode(std::vector<WorkshopItem>{ gone }, MT::kReportWorkshopGone));  // ... and sent after the second
		Minutes(f, { &host, &bob }, 1);
		CHECK(bob.shown.At(200.0f) == 1);
		CHECK(Same(bob, host));
	}
}

TEST("pieces stay: a friend who joins while the host builds is shown every piece, and one who joins later too")
{
	Fixture f{ Hosted() };
	Player  host{ f, HOST, HOST_NEW }, bob{ f, FRIEND, FRIEND_NEW }, carol{ f, THIRD, 0xC0 }, late{ f, LATE, 0xD0 };
	host.Join("Host", HOST_ID, true);
	host.Record();
	for (std::uint32_t i = 0; i < 120; ++i) {
		host.Place(FIRST + i, 10.0f * static_cast<float>(i + 1));
		if (i == 40) {
			bob.Join("Bob", FRIEND_ID);
		} else if (i == 45) {
			bob.Record();
		} else if (i == 80) {
			carol.Join("Carol", 0xC0C0);
		}
		if (i % 20 == 19) {
			Sync(f, HOST);
			f.Advance(std::chrono::milliseconds(200));
		}
	}
	Minutes(f, { &host, &bob, &carol }, 2);
	late.Join("Dave", 0xD0D0);
	late.Record();
	Minutes(f, { &host, &bob, &carol, &late }, 1);
	for (const auto* player : { &bob, &carol, &late }) {
		CHECK(Same(*player, host));
		CHECK(player->shown.emptied.empty());
	}
}

TEST("pieces stay: a friend's build handed to the host stands for everyone, at once or once the host is near")
{
	for (const bool hostNear : { true, false }) {
		Fixture f{ Hosted() };
		Player  host{ f, HOST, HOST_NEW }, bob{ f, FRIEND, FRIEND_NEW }, carol{ f, THIRD, 0xC0 };
		host.Join("Host", HOST_ID, true);
		bob.Join("Bob", FRIEND_ID);
		carol.Join("Carol", 0xC0C0);
		for (auto* player : { &host, &bob, &carol }) {
			player->Record();
			player->Hear();
		}
		WorkshopRequest ask;
		ask.seq = 7;
		ask.workshop = BENCH;
		ask.base = WALL;
		ask.position = { 300.0f, 0.0f, 0.0f };
		ask.target = FIRST;
		f.fake->Deliver(FRIEND, Protocol::Encode(ask, MT::kReportWorkshopRequest));
		bool near = hostNear;
		bool made = false, applied = false, waits = false;
		for (int i = 0; i < 40 && !applied; ++i) {
			const auto packets = Received(f, HOST);
			host.shown.Take(packets);
			for (const auto& request : Decoded(packets, MT::kWorkshopRequest, [](auto a_data) { return Protocol::DecodeWorkshopRequest(a_data); })) {
				WorkshopAnswer answer;
				answer.seq = request.seq;
				answer.playerId = request.playerId;
				answer.op = request.op;
				answer.workshop = request.workshop;
				answer.why = near ? WorkshopAnswer::Why::kApplied : WorkshopAnswer::Why::kBenchNotLoaded;
				if (near) {
					if (!made) {
						host.Place(FIRST + 0x100, request.position[0]);  // the host's game reports the piece it made, then answers
						made = true;
					}
					answer.refId = FIRST + 0x100;
				}
				f.fake->Deliver(HOST, Protocol::Encode(answer, MT::kReportWorkshopAnswer));
			}
			Sync(f, HOST);
			const auto friends = Received(f, FRIEND);
			bob.shown.Take(friends);
			for (const auto& answer : Decoded(friends, MT::kWorkshopAnswer, [](auto a_data) { return Protocol::DecodeWorkshopAnswer(a_data); })) {
				if (answer.why == WorkshopAnswer::Why::kWaits) {
					waits = true;
					bob.Place(FIRST, 300.0f);  // it stays theirs meanwhile, and the others see it
				} else {
					CHECK(answer.why == WorkshopAnswer::Why::kApplied);
					CHECK(answer.refId == FIRST + 0x100);
					CHECK(bob.shown.At(300.0f) == 1);  // the host's piece came before the answer that takes theirs
					applied = true;
				}
			}
			carol.Hear();
			if (waits) {
				CHECK(carol.shown.At(300.0f) >= 1);
			}
			if (i == 5) {
				near = true;
			}
			f.Advance(std::chrono::seconds(5));
		}
		CHECK(applied);
		CHECK(waits == !hostNear);
		Minutes(f, { &host, &carol }, 2);
		CHECK(carol.shown.At(300.0f) == 1);
		CHECK(carol.shown.emptied.empty());
		CHECK(host.shown.At(300.0f) == 0);  // theirs went for the host, whose own stands there
	}
}
