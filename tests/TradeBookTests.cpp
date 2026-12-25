// Giving a friend an item directly, our game's half (src/game/TradeBook.h): the window's items go back to our player
// before anything is given, an offer takes out that very item or none, and whatever ends a link or a world in between, each
// item is in one inventory. The last test runs two games' halves against the server.

#include "ServerFixture.h"

#include "game/TradeBook.h"

#include <functional>

using namespace TestServer;
using namespace std::chrono_literals;
using TradeBook::Notice;
using TradeBook::Stack;

namespace
{
	constexpr std::uint32_t WORLD = 0x0000003C;
	constexpr std::uint32_t PISTOL = 0x0004822D;
	constexpr std::uint32_t CAPS = 0x0000000F;
	constexpr std::uint32_t US = 7;
	constexpr std::uint32_t FRIEND = 8;

	Stack Pistol(std::string a_name = {}, float a_health = -1.0f, std::int64_t a_count = 1)
	{
		Stack out{ .count = a_count, .givable = true };
		out.item.base = PISTOL;
		out.item.templateIndex = 3;
		out.item.mods = { { 0x0004F46B, 0, 0 } };
		out.item.health = a_health;
		out.item.name = std::move(a_name);
		return out;
	}

	Stack Caps(std::int64_t a_count)
	{
		Stack out{ .count = a_count, .givable = true };
		out.item.base = CAPS;
		out.item.templateIndex = 0xFFFF;
		return out;
	}

	// A game's inventories and its record, as the rules need them.
	struct World
	{
		std::vector<Stack>      player;
		std::set<std::uint64_t> made;
		std::set<std::uint32_t> taken;

		void Put(const Stack& a_stack)
		{
			for (auto& stack : player) {
				if (TradeBook::ClassOf(stack.item) == TradeBook::ClassOf(a_stack.item) && !stack.equipped && stack.givable == a_stack.givable) {
					stack.count += a_stack.count;
					return;
				}
			}
			player.push_back(a_stack);
		}

		[[nodiscard]] std::int64_t Count(const Stack& a_like) const
		{
			std::int64_t out = 0;
			for (const auto& stack : player) {
				out += TradeBook::ClassOf(stack.item) == TradeBook::ClassOf(a_like.item) ? stack.count : 0;
			}
			return out;
		}
	};

	struct Told
	{
		Notice        notice{};
		std::uint32_t who = 0;
		std::size_t   n = 0;
		std::int32_t  count = 0;
	};

	class FakeGame final :
		public TradeBook::Engine
	{
	public:
		World                                  world;
		std::vector<Stack>                     box;
		bool                                   boxStuck = false;
		bool                                   beside = true;
		bool                                   ready = true;
		bool                                   addFails = false;
		std::set<std::uint32_t>                unknownBases;
		std::vector<std::vector<std::uint8_t>> sent;
		std::vector<Told>                      told;
		std::uint64_t                          nonce = 1000;
		TradeBook::Clock::time_point           now{ 1h };

		bool               Open(std::uint32_t) override { return true; }
		std::vector<Stack> Holds() override { return box; }
		bool               Return() override
		{
			if (boxStuck) {
				return false;
			}
			for (const auto& stack : std::exchange(box, {})) {
				world.Put(stack);
			}
			return true;
		}
		std::vector<Stack> Carried(std::uint32_t a_base) override
		{
			std::vector<Stack> out;
			std::ranges::copy_if(world.player, std::back_inserter(out), [&](const Stack& a_stack) { return a_stack.item.base == a_base; });
			return out;
		}
		bool Remove(std::uint32_t a_base, std::uint32_t a_stack, std::int32_t a_count) override
		{
			for (auto it = world.player.begin(); it != world.player.end(); ++it) {
				if (it->item.base == a_base && a_stack-- == 0) {
					CHECK(it->count >= a_count);
					it->count -= a_count;
					if (it->count == 0) {
						world.player.erase(it);
					}
					return true;
				}
			}
			return false;
		}
		bool Add(const Protocol::DroppedItem& a_item) override
		{
			if (!addFails) {
				world.Put({ .item = a_item, .count = a_item.count, .givable = true });
			}
			return !addFails;
		}
		bool Placeable(const Protocol::DroppedItem& a_item) override { return !unknownBases.contains(a_item.base); }
		bool Ready() override { return ready; }
		bool Beside(std::uint32_t) override { return beside; }
		std::optional<TradeBook::Place> Here() override { return TradeBook::Place{ .worldspace = WORLD, .x = 1000.0f }; }
		void Send(std::vector<std::uint8_t> a_packet) override { sent.push_back(std::move(a_packet)); }
		void Notify(Notice a_notice, std::uint32_t a_friend, const Protocol::DroppedItem& a_item, std::size_t a_n) override
		{
			told.push_back({ a_notice, a_friend, a_n, a_item.count });
		}
		std::uint64_t                NewNonce() override { return ++nonce; }
		TradeBook::Clock::time_point Now() override { return now; }
		void                         Made(std::uint64_t a_nonce) override { world.made.insert(a_nonce); }
		bool                         HasMade(std::uint64_t a_nonce) override { return world.made.contains(a_nonce); }
		void                         Took(std::uint32_t a_dropId) override { world.taken.insert(a_dropId); }
		bool                         HasTaken(std::uint32_t a_dropId) override { return world.taken.contains(a_dropId); }
	};

	// One game's half alone; the test answers as the server.
	struct Alone
	{
		FakeGame          game;
		TradeBook::Client client{ game };

		Alone() { client.Welcome(US); }

		std::vector<Protocol::Trade> Reports()
		{
			std::vector<Protocol::Trade> out;
			for (const auto& packet : std::exchange(game.sent, {})) {
				if (Protocol::PeekType(packet) == MT::kReportTrade) {
					const auto trade = Protocol::DecodeTrade(packet);
					REQUIRE(trade);
					out.push_back(*trade);
				}
			}
			return out;
		}

		std::vector<Protocol::ClaimDrop> Claims()
		{
			std::vector<Protocol::ClaimDrop> out;
			for (const auto& packet : std::exchange(game.sent, {})) {
				if (Protocol::PeekType(packet) == MT::kClaimDrop) {
					const auto claim = Protocol::DecodeClaimDrop(packet);
					REQUIRE(claim);
					out.push_back(*claim);
				}
			}
			return out;
		}

		// Our player gives a_stacks (taken out of what they carry): what was reported.
		std::vector<Protocol::Trade> Give(const std::vector<Stack>& a_stacks)
		{
			REQUIRE(client.Open(FRIEND));
			game.box = a_stacks;
			client.Close(true);
			CHECK(game.box.empty());
			return Reports();
		}

		void Answer(Protocol::Trade a_trade, std::uint32_t a_dropId)
		{
			a_trade.item.dropId = a_dropId;
			a_trade.item.ownerId = US;
			client.Placed(a_trade);
		}

		// Another player's item, waiting for us.
		void GivenToUs(const Stack& a_stack, std::uint32_t a_dropId)
		{
			auto item = a_stack.item;
			item.count = static_cast<std::int32_t>(a_stack.count);
			item.dropId = a_dropId;
			item.ownerId = FRIEND;
			item.nonce = 1;
			client.Placed({ US, item });
		}

		const std::vector<Told>& Said()
		{
			game.now += 1s;
			client.Frame();
			return game.told;
		}
	};
}

TEST("trade book: the window's items are back with our player before any is given, and those that can't be given stay")
{
	Alone a;
	auto  quest = Pistol("Quest");
	quest.givable = false;
	const auto reports = a.Give({ Pistol("Mine", 0.5f), quest, Caps(500) });
	CHECK(a.game.world.Count(Pistol("Mine", 0.5f)) == 1);
	CHECK(a.game.world.Count(quest) == 1);
	CHECK(a.game.world.Count(Caps(1)) == 500);
	REQUIRE(reports.size() == 2);
	CHECK(reports[0].receiverId == FRIEND);
	CHECK(reports[0].item.name == "Mine");
	CHECK(reports[0].item.mods == Pistol().item.mods);
	CHECK(reports[0].item.worldspace == WORLD);
	CHECK(reports[1].item.count == 500);
	const auto& said = a.Said();
	REQUIRE(said.size() == 1);
	CHECK(said[0].notice == Notice::kNotGiven);
	CHECK(said[0].n == 1);
}

TEST("trade book: more than one drop holds goes as several")
{
	Alone      a;
	const auto reports = a.Give({ Caps(70000) });
	REQUIRE(reports.size() == 3);
	CHECK(reports[0].item.count == Protocol::MAX_DROP_COUNT);
	CHECK(reports[0].item.count + reports[1].item.count + reports[2].item.count == 70000);
	for (std::uint32_t i = 0; i < 3; ++i) {
		a.Answer(reports[i], i + 1);
	}
	CHECK(a.game.world.Count(Caps(1)) == 0);
	CHECK(a.client.Waiting() == 3);
}

TEST("trade book: a window that must close gives nothing, and a container that won't empty is asked again until it does")
{
	Alone a;
	REQUIRE(a.client.Open(FRIEND));
	CHECK(!a.client.Open(FRIEND));
	a.game.box = { Pistol() };
	a.client.Close(false);  // before a save, a load, a door, a kill, a lost link
	CHECK(a.game.world.Count(Pistol()) == 1);
	CHECK(a.Reports().empty());

	REQUIRE(a.client.Open(FRIEND));
	a.game.box = { Pistol("Second") };
	a.game.boxStuck = true;
	a.client.Close(true);
	CHECK(a.Reports().empty());  // not given while it is still in there
	CHECK(!a.client.Open(FRIEND));
	a.client.Frame();
	CHECK(a.client.Returning());
	CHECK(!a.client.Settle());
	a.game.boxStuck = false;
	a.client.Frame();
	CHECK(a.game.world.Count(Pistol("Second")) == 1);
	CHECK(a.client.Open(FRIEND));

	// The session ends with the window open.
	a.game.box = { Pistol("Third") };
	a.client.Reset();
	CHECK(a.game.world.Count(Pistol("Third")) == 1);
	CHECK(a.Reports().empty());
	CHECK(!a.client.Open(FRIEND));
}

TEST("trade book: a container that wouldn't empty as the session ended is asked again with no session")
{
	Alone a;
	REQUIRE(a.client.Open(FRIEND));
	a.game.box = { Pistol() };
	a.game.boxStuck = true;
	a.client.Reset();
	CHECK(a.client.Returning());
	CHECK(!a.client.Settle());
	a.game.boxStuck = false;
	CHECK(a.client.Settle());
	CHECK(a.game.world.Count(Pistol()) == 1);
	CHECK(a.client.Settle());
	CHECK(a.game.world.Count(Pistol()) == 1);
	CHECK(a.Reports().empty());
}

TEST("trade book: a friend no longer beside us gets nothing")
{
	Alone a;
	REQUIRE(a.client.Open(FRIEND));
	a.game.box = { Pistol(), Caps(5) };
	a.game.beside = false;
	a.client.Close(true);
	CHECK(a.Reports().empty());
	CHECK(a.game.world.Count(Pistol()) == 1);
	const auto& said = a.Said();
	REQUIRE(said.size() == 1);
	CHECK(said[0].n == 2);
	CHECK(!a.client.Open(FRIEND));
}

TEST("trade book: an offer takes that very item, its condition too, and one not worn first")
{
	Alone a;
	a.game.world.player = { Pistol({}, 1.0f), Pistol("Named", 0.5f) };
	auto worn = Pistol({}, 0.5f);
	worn.equipped = true;
	a.game.world.player.push_back(worn);
	const auto reports = a.Give({ Pistol({}, 0.5f) });
	REQUIRE(reports.size() == 1);
	a.Answer(reports[0], 1);
	const auto claims = a.Claims();
	REQUIRE(claims.size() == 1);
	CHECK(claims[0].op == Protocol::DropClaim::kPlaced);
	CHECK(a.game.world.made.contains(reports[0].item.nonce));
	CHECK(a.game.world.Count(Pistol({}, 1.0f)) == 1);
	CHECK(a.game.world.Count(Pistol("Named", 0.5f)) == 1);
	REQUIRE(a.game.world.Count(Pistol({}, 0.5f)) == 1);
	CHECK(a.game.world.player.back().equipped);
	CHECK(a.client.Waits() == (std::map<std::uint32_t, std::size_t>{ { FRIEND, 1 } }));
}

TEST("trade book: an offer whose item was used up meanwhile is kept, and nothing of it leaves")
{
	Alone      a;
	const auto reports = a.Give({ Caps(100) });
	REQUIRE(reports.size() == 1);
	a.game.world.player = { Caps(60) };
	a.Answer(reports[0], 1);
	const auto claims = a.Claims();
	REQUIRE(claims.size() == 1);
	CHECK(claims[0].op == Protocol::DropClaim::kKept);
	CHECK(a.game.world.Count(Caps(1)) == 60);
	CHECK(a.game.world.made.empty());
	CHECK(a.client.Waiting() == 0);
}

TEST("trade book: a refused item stays, and what comes together is said together")
{
	Alone      a;
	const auto reports = a.Give({ Pistol("A"), Pistol("B"), Pistol("C") });
	REQUIRE(reports.size() == 3);
	a.Answer(reports[0], 0);
	a.Answer(reports[1], 0);
	a.Answer(reports[2], 3);
	a.client.Gone({ 3, FRIEND });
	CHECK(a.game.world.player.size() == 2);
	const auto said = a.Said();
	REQUIRE(said.size() == 2);
	for (const auto& line : said) {
		CHECK(line.who == FRIEND);
		CHECK(line.n == (line.notice == Notice::kGave ? 1u : 2u));
	}
	CHECK(a.client.Waits().empty());
}

TEST("trade book: an item given to us is taken at once, whole, and only once it is granted")
{
	Alone a;
	a.game.ready = false;
	a.GivenToUs(Caps(300), 5);
	a.client.Frame();
	CHECK(a.Claims().empty());  // a load is under way
	a.game.ready = true;
	a.client.Frame();
	a.client.Frame();
	const auto claims = a.Claims();
	REQUIRE(claims.size() == 1);
	CHECK(claims[0].op == Protocol::DropClaim::kTake);
	CHECK(a.game.world.player.empty());
	CHECK(a.client.Gone({ 5, US }));
	CHECK(a.game.world.Count(Caps(1)) == 300);
	CHECK(a.game.world.taken.contains(5));
	a.GivenToUs(Caps(300), 5);  // told of again: the session hears that we have it, and nothing comes twice
	CHECK(a.Claims().size() == 1);
	a.client.Gone({ 5, US });
	CHECK(a.game.world.Count(Caps(1)) == 300);
	// Another's take came first.
	a.GivenToUs(Pistol(), 6);
	a.client.Frame();
	CHECK(a.client.Gone({ 6, FRIEND }));
	CHECK(a.game.world.Count(Pistol()) == 0);
	CHECK(!a.client.Gone({ 99, FRIEND }));  // no trade: Drops' to handle
}

TEST("trade book: an item our game can't put in is given back, and tried again after a load alone")
{
	Alone a;
	a.game.addFails = true;
	a.GivenToUs(Pistol(), 5);
	a.client.Frame();
	a.Claims();
	a.client.Gone({ 5, US });
	auto claims = a.Claims();
	REQUIRE(claims.size() == 1);
	CHECK(claims[0].op == Protocol::DropClaim::kGiveBack);
	CHECK(a.game.world.taken.empty());
	a.game.addFails = false;
	a.client.Frame();
	CHECK(a.Claims().empty());
	a.client.GameLoaded();
	a.client.Frame();
	CHECK(a.Claims().size() == 1);

	// One our game can't make is never asked for: its giver sees it waiting.
	a.game.unknownBases = { CAPS };
	a.GivenToUs(Caps(1), 6);
	a.client.Frame();
	CHECK(a.Claims().empty());
}

TEST("trade book: what a friend hasn't taken is said once, and our player takes it back")
{
	Alone      a;
	const auto reports = a.Give({ Pistol("A"), Pistol("B") });
	REQUIRE(reports.size() == 2);
	a.Answer(reports[0], 1);
	a.Answer(reports[1], 2);
	a.Claims();
	CHECK(a.Said().empty());
	a.game.now += TradeBook::WAITS_AFTER;
	a.client.Frame();
	REQUIRE(a.Said().size() == 1);
	CHECK(a.game.told[0].notice == Notice::kWaits);
	CHECK(a.game.told[0].n == 2);
	a.game.now += 1h;
	a.client.Frame();
	CHECK(a.Said().size() == 1);
	a.client.TakeBack(FRIEND + 1);
	CHECK(a.Claims().empty());
	a.client.TakeBack(FRIEND);
	a.client.TakeBack(FRIEND);
	CHECK(a.Claims().size() == 2);
	a.client.Gone({ 1, US });
	a.client.Gone({ 2, FRIEND });  // the friend's take came first
	CHECK(a.game.world.Count(Pistol("A")) == 1);
	CHECK(a.game.world.Count(Pistol("B")) == 0);
	CHECK(a.client.Waits().empty());
}

TEST("trade book: an offer that comes after a load is kept, and a grant from before it gives nothing")
{
	Alone      a;
	const auto reports = a.Give({ Pistol("A") });
	REQUIRE(reports.size() == 1);
	a.GivenToUs(Caps(3), 9);
	a.client.Frame();
	a.Claims();
	a.client.GameLoaded();
	a.Answer(reports[0], 1);
	auto claims = a.Claims();
	REQUIRE(claims.size() == 1);
	CHECK(claims[0].op == Protocol::DropClaim::kKept);
	CHECK(a.game.world.Count(Pistol("A")) == 1);
	CHECK(a.client.Gone({ 9, US }));
	CHECK(a.game.world.Count(Caps(1)) == 0);
	CHECK(a.game.world.taken.empty());
}

TEST("trade book: a new welcome starts afresh: what was asked or waited on the old link is told anew")
{
	Alone      a;
	const auto reports = a.Give({ Pistol("A"), Pistol("B") });
	REQUIRE(reports.size() == 2);
	a.Answer(reports[0], 1);
	a.Claims();
	CHECK(a.client.Waiting() == 1);
	CHECK(a.client.Pending() == 1);
	a.client.Welcome(US);
	CHECK(a.client.Waiting() == 0);
	CHECK(a.client.Pending() == 0);
	a.Answer(reports[1], 2);  // an offer of the old link's: the item stays
	const auto claims = a.Claims();
	REQUIRE(claims.size() == 1);
	CHECK(claims[0].op == Protocol::DropClaim::kKept);
	CHECK(a.game.world.Count(Pistol("B")) == 1);
}

// ---- both games' halves and the server ------------------------------------------------------------------------------

namespace
{
	struct Player
	{
		PeerId            peer = 0;
		std::string       name;
		std::uint64_t     identity = 0;
		FakeGame          game;
		TradeBook::Client client{ game };
		std::uint32_t     id = 0;
		std::uint64_t     session = 0;
		World             save;

		Player(PeerId a_peer, std::string a_name, std::uint64_t a_identity) :
			peer(a_peer),
			name(std::move(a_name)),
			identity(a_identity)
		{
			game.nonce = a_identity << 32;
		}

		void Flush(Fixture& a_f)
		{
			for (auto& packet : std::exchange(game.sent, {})) {
				a_f.fake->Deliver(peer, std::move(packet));
			}
		}

		void Join(Fixture& a_f)
		{
			const auto welcome = a_f.Join(peer, Fixture::MakeHello(name, identity));
			REQUIRE(welcome);
			id = welcome->playerId;
			session = welcome->sessionId;
			StandAt(a_f, peer, 0, WORLD, 1000.0f, 0.0f, 0.0f);
			client.Welcome(id);
			Record(a_f);
		}

		void Record(Fixture& a_f)
		{
			a_f.fake->Settle();
			a_f.Advance(1s);
			const auto& w = game.world;
			a_f.fake->Deliver(peer, Protocol::Encode(Protocol::DropRecord{ session, { w.made.begin(), w.made.end() }, { w.taken.begin(), w.taken.end() } }));
		}

		void Relink(Fixture& a_f)
		{
			client.Reset();
			game.sent.clear();  // said into a dead link
			Received(a_f, peer);
			a_f.fake->Drop(peer);
			a_f.Advance(10s);
			Join(a_f);
		}

		void Load(Fixture& a_f)
		{
			client.Close(false);
			game.world = save;
			client.GameLoaded();
			Record(a_f);
		}

		bool Pump(Fixture& a_f)
		{
			bool any = false;
			for (const auto& packet : Received(a_f, peer)) {
				if (const auto type = Protocol::PeekType(packet); type == MT::kTrade) {
					const auto trade = Protocol::DecodeTrade(packet);
					REQUIRE(trade);
					client.Placed(*trade);
					any = true;
				} else if (type == MT::kDropGone) {
					const auto gone = Protocol::DecodeDropGone(packet);
					REQUIRE(gone);
					client.Gone(*gone);
					any = true;
				}
			}
			client.Frame();
			any = any || !game.sent.empty();
			Flush(a_f);
			return any;
		}

		// The item is moved into the window, or (a_close) the window closes.
		void Offer(std::uint32_t a_to, const Stack& a_item)
		{
			if (client.Open(a_to) && game.world.Count(a_item) != 0) {
				std::erase_if(game.world.player, [&](const Stack& a_stack) { return TradeBook::ClassOf(a_stack.item) == TradeBook::ClassOf(a_item.item); });
				game.box.push_back(a_item);
			}
		}
	};
}

// The server's own test with these two halves in place of its own: before any two steps a link goes, or a save from before
// it all is loaded, the window open at the first of them.
TEST("trade book: a link that goes or an old save loaded at any two steps loses nothing and doubles nothing, the window open too")
{
	enum class What
	{
		kNothing,
		kLink,
		kLoad,
	};
	constexpr int STEPS = 9;
	std::size_t   doubled = 0;
	Fixture       f;
	f.HoldClock();
	Player alice(1, "Alice", 0xA);
	Player bob(2, "Bob", 0xB);
	alice.Join(f);
	bob.Join(f);
	const auto settle = [&] {
		for (int quiet = 0, i = 0; quiet < 2; ++i) {
			REQUIRE(i < 50);
			const bool a = alice.Pump(f), b = bob.Pump(f);
			quiet = a || b ? 0 : quiet + 1;
		}
	};
	settle();
	int        number = 0;
	const auto run = [&](int a_first, What a_one, bool a_oneIsBob, int a_second, What a_two, bool a_twoIsBob) {
		const auto gun = Pistol(std::format("Gun {}", ++number));
		const auto armor = Pistol(std::format("Armor {}", number), 0.5f);
		alice.game.world.player = { gun };
		bob.game.world.player = { armor };
		alice.save = alice.game.world;
		bob.save = bob.game.world;
		std::size_t mayDouble = 0;
		const auto  happen = [&](What a_what, bool a_bob) {
			auto&       who = a_bob ? bob : alice;
			const auto& own = a_bob ? armor : gun;
			if (a_what == What::kLoad) {
				mayDouble += who.game.world.Count(own) == 0 && who.game.box.empty() ? 1 : 0;
				who.Load(f);
			} else if (a_what == What::kLink) {
				who.Relink(f);
			}
		};
		for (int step = 0; step < STEPS; ++step) {
			if (step == a_first) {
				happen(a_one, a_oneIsBob);
			}
			if (step == a_second) {
				happen(a_two, a_twoIsBob);
			}
			switch (step) {
			case 0:
				alice.Offer(bob.id, gun);
				break;
			case 1:
				bob.Offer(alice.id, armor);
				break;
			case 2:
				alice.client.Close(true);
				alice.Flush(f);
				break;
			case 3:
				bob.client.Close(true);
				bob.Flush(f);
				break;
			default:
				step % 2 == 0 ? alice.Pump(f) : bob.Pump(f);
			}
		}
		settle();
		for (const auto& item : { gun, armor }) {
			const auto held = alice.game.world.Count(item) + bob.game.world.Count(item);
			CHECK(held >= 1);
			CHECK(held <= 2);
			if (held == 2) {
				++doubled;
				CHECK(mayDouble != 0);
			}
		}
		if (a_one == What::kNothing) {
			CHECK(alice.game.world.Count(armor) == 1);
			CHECK(bob.game.world.Count(gun) == 1);
		}
	};
	run(-1, What::kNothing, false, -1, What::kNothing, false);
	for (int first = 0; first < STEPS; ++first) {
		for (const auto one : { What::kLink, What::kLoad }) {
			for (const bool oneIsBob : { false, true }) {
				run(first, one, oneIsBob, -1, What::kNothing, false);
				for (int second = first; second < STEPS; ++second) {
					for (const auto two : { What::kLink, What::kLoad }) {
						for (const bool twoIsBob : { false, true }) {
							run(first, one, oneIsBob, second, two, twoIsBob);
						}
					}
				}
			}
		}
	}
	CHECK(number > 700);
	CHECK(doubled != 0);  // the exception is there, so the runs reach it
}
