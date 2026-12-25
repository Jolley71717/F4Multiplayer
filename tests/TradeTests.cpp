// Items one player gives another directly (Protocol::Trade): a drop with a receiver. The server's half: its book
// (common/DropStore.h), who is told and who may take, and what is left when a link goes or a save is loaded at any step.

#include "ServerFixture.h"

#include "DropStore.h"
#include "SessionFile.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <set>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	constexpr std::uint32_t WORLD = 0x0000003C;
	constexpr std::uint32_t CAPS = 0x0000000F;

	Protocol::DroppedItem Gun(std::uint64_t a_nonce)
	{
		Protocol::DroppedItem item;
		item.nonce = a_nonce;
		item.base = 0x0004F46A;
		item.count = 1;
		item.templateIndex = 3;
		item.mods = { { 0x0004F46B, 0, 0 }, { 0x001C3D37, 1, 0 } };
		item.health = 0.5f;
		item.name = "Old Reliable";
		item.worldspace = WORLD;
		item.x = 1000.0f;
		return item;
	}

	Protocol::DroppedItem For(std::uint32_t a_receiver, Protocol::DroppedItem a_item)
	{
		a_item.receiverId = a_receiver;
		return a_item;
	}

	std::vector<Protocol::Trade> Trades(const std::vector<std::vector<std::uint8_t>>& a_packets)
	{
		return Decoded(a_packets, MT::kTrade, [](auto a_data) { return Protocol::DecodeTrade(a_data); });
	}

	std::vector<Protocol::DropGone> Gone(const std::vector<std::vector<std::uint8_t>>& a_packets)
	{
		return Decoded(a_packets, MT::kDropGone, [](auto a_data) { return Protocol::DecodeDropGone(a_data); });
	}

	// What a_packets say of trades: none for a player they are not told to.
	std::size_t Told(const std::vector<std::vector<std::uint8_t>>& a_packets) { return Trades(a_packets).size() + Gone(a_packets).size() + Count(a_packets, MT::kDropPlaced); }

	void Report(Fixture& a_f, PeerId a_peer, std::uint32_t a_receiver, const Protocol::DroppedItem& a_item)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::Trade{ a_receiver, a_item }, MT::kReportTrade));
	}

	void Claim(Fixture& a_f, PeerId a_peer, std::uint32_t a_dropId, Protocol::DropClaim a_op = Protocol::DropClaim::kTake)
	{
		a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::ClaimDrop{ a_dropId, a_op }));
	}

	// a_owner gives a_item to a_receiver and their game lets go of it: it waits. Its drop ID.
	std::uint32_t Given(DropStore& a_store, std::uint32_t a_owner, std::uint32_t a_receiver, std::uint64_t a_nonce)
	{
		const auto added = a_store.Add(a_owner, For(a_receiver, Gun(a_nonce)));
		REQUIRE(added.drop);
		REQUIRE(a_store.Confirm(a_owner, added.drop->dropId));
		return added.drop->dropId;
	}

	std::vector<std::uint8_t> ReadBytes(const std::filesystem::path& a_path)
	{
		std::ifstream in(a_path, std::ios::binary);
		return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
	}

	// A game as far as trades go: what its player has (by the item's nonce), what its save records, and what it does with
	// each message. It takes what is given to it at once.
	struct Game
	{
		struct World
		{
			std::set<std::uint64_t> has;
			std::set<std::uint64_t> made;
			std::set<std::uint32_t> taken;
		};

		PeerId                                 peer = 0;
		std::string                            name;
		std::uint64_t                          identity = 0;
		std::uint32_t                          id = 0;
		std::uint64_t                          session = 0;
		World                                  world;
		World                                  save;
		std::set<std::uint64_t>                pending;  // reported, not answered
		std::map<std::uint32_t, std::uint64_t> waiting;  // to us or from us: the item by its drop ID

		void Join(Fixture& a_f)
		{
			const auto welcome = a_f.Join(peer, Fixture::MakeHello(name, identity));
			REQUIRE(welcome);
			id = welcome->playerId;
			session = welcome->sessionId;
			StandAt(a_f, peer, 0, WORLD, 1000.0f, 0.0f, 0.0f);
			Say(a_f);
		}

		void Say(Fixture& a_f)
		{
			a_f.fake->Settle();
			a_f.Advance(1s);  // past the time between two records
			a_f.fake->Deliver(peer, Protocol::Encode(Protocol::DropRecord{ session, { world.made.begin(), world.made.end() }, { world.taken.begin(), world.taken.end() } }));
		}

		void Give(Fixture& a_f, std::uint32_t a_to, std::uint64_t a_nonce)
		{
			pending.insert(a_nonce);
			Report(a_f, peer, a_to, Gun(a_nonce));
		}

		// The link goes, with whatever was on its way to us; we join again.
		void Relink(Fixture& a_f)
		{
			Received(a_f, peer);
			a_f.fake->Drop(peer);
			pending.clear();
			waiting.clear();
			a_f.Advance(10s);  // past the time between two hellos
			Join(a_f);
		}

		void Load(Fixture& a_f)
		{
			world = save;
			pending.clear();
			Say(a_f);
		}

		// Everything on its way to us, handled. Whether anything came.
		bool Pump(Fixture& a_f)
		{
			bool any = false;
			for (const auto& packet : Received(a_f, peer)) {
				if (const auto type = Protocol::PeekType(packet); type == MT::kTrade) {
					const auto trade = Protocol::DecodeTrade(packet);
					REQUIRE(trade);
					any = true;
					const auto& item = trade->item;
					REQUIRE((trade->receiverId == id || item.ownerId == id));
					if (item.dropId == 0) {
						pending.erase(item.nonce);
						continue;
					}
					waiting[item.dropId] = item.nonce;
					if (item.ownerId == id && pending.erase(item.nonce) != 0) {
						if (world.has.erase(item.nonce) != 0) {
							world.made.insert(item.nonce);
							Claim(a_f, peer, item.dropId, Protocol::DropClaim::kPlaced);
						} else {
							Claim(a_f, peer, item.dropId, Protocol::DropClaim::kKept);
						}
					} else if (trade->receiverId == id) {
						Claim(a_f, peer, item.dropId);
					}
				} else if (type == MT::kDropGone) {
					const auto gone = Protocol::DecodeDropGone(packet);
					REQUIRE(gone);
					any = true;
					if (gone->takerId == id && !world.taken.contains(gone->dropId)) {
						REQUIRE(waiting.contains(gone->dropId));
						world.has.insert(waiting.at(gone->dropId));
						world.taken.insert(gone->dropId);
					}
				}
			}
			return any;
		}
	};
}

// ---- the messages and the book --------------------------------------------------------------------------------

TEST("trade: the message carries the item whole, and none is read with no receiver, to its own giver, or broken")
{
	auto item = Gun(7);
	item.ownerId = 1;
	for (const auto type : { MT::kReportTrade, MT::kTrade }) {
		const auto read = Protocol::DecodeTrade(Protocol::Encode(Protocol::Trade{ 2, item }, type));
		REQUIRE(read);
		CHECK(*read == (Protocol::Trade{ 2, item }));
		CHECK(!Protocol::DecodeTrade(Protocol::Encode(Protocol::Trade{ 0, item }, type)));
		CHECK(!Protocol::DecodeTrade(Protocol::Encode(Protocol::Trade{ 1, item }, type)));
		auto longer = Protocol::Encode(Protocol::Trade{ 2, item }, type);
		longer.push_back(0);
		CHECK(!Protocol::DecodeTrade(longer));
	}
}

TEST("trade: only its receiver takes it, or its giver to have it back; it is listed for nobody else")
{
	DropStore  store;
	const auto first = Given(store, 1, 2, 1);
	const auto second = Given(store, 1, 2, 2);
	CHECK(!store.Take(3, first));
	CHECK(store.Lying().empty());
	CHECK(store.TradesOf(1).size() == 2);
	CHECK(store.TradesOf(2).size() == 2);
	CHECK(store.TradesOf(3).empty());
	CHECK(store.Take(2, first));
	CHECK(store.TakerFor(first, 1) == 2);
	CHECK(store.TakerFor(first, 3) == 0);
	CHECK(store.Take(1, second));
	CHECK(!store.Take(2, second));
	CHECK(store.Add(1, For(1, Gun(3))).outcome == DropStore::Outcome::kInvalid);  // to themselves
}

TEST("trade: at a cap it is refused and throws away no drop, and no newer drop makes it go")
{
	DropStore  store{ { .lying = 8, .taken = 8, .perOwner = 2 } };
	const auto lay = [&](const Protocol::DroppedItem& a_item) {
		const auto added = store.Add(1, a_item);
		return added.drop && store.Confirm(1, added.drop->dropId) ? added.evicted.size() : 99;
	};
	CHECK(lay(Gun(1)) == 0);
	CHECK(lay(Gun(2)) == 0);
	const auto full = store.Add(1, For(2, Gun(3)));
	CHECK(full.outcome == DropStore::Outcome::kOwnerFull);
	CHECK(full.evicted.empty());
	CHECK(store.LyingCount() == 2);
	CHECK(store.Take(1, 1));
	CHECK(lay(For(2, Gun(4))) == 0);
	CHECK(lay(Gun(5)) == 1);  // the loose one makes way, not the trade
	CHECK(store.TradesOf(2).size() == 1);
	CHECK(store.Take(1, store.Lying().at(0).dropId));
	CHECK(lay(For(2, Gun(6))) == 0);
	CHECK(store.Add(1, Gun(7)).outcome == DropStore::Outcome::kOwnerFull);  // only trades there: nothing makes way
}

TEST("trade: the session file keeps who each is for, waiting, offered or taken, in a layout of its own")
{
	DropStore  store;
	const auto waits = Given(store, 1, 2, 1);
	const auto taken = Given(store, 1, 2, 2);
	REQUIRE(store.Take(2, taken));
	REQUIRE(store.Add(1, For(2, Gun(3))).drop);
	store.DropOffers(1);  // she left: the offer waits for her record

	SessionFile::Snapshot snapshot;
	snapshot.contentHash = 1;
	snapshot.sessionId = 5;
	snapshot.drops = store.All();
	REQUIRE(snapshot.drops.size() == 3);
	const auto layoutOf = [](const std::vector<std::uint8_t>& a_bytes) {
		std::uint16_t layout = 0;
		std::memcpy(&layout, a_bytes.data() + 4, sizeof(layout));
		return layout;
	};
	auto bytes = SessionFile::Encode(snapshot);
	CHECK(layoutOf(bytes) == SessionFile::TRADES);
	const auto read = SessionFile::Decode(bytes);
	REQUIRE(read);
	CHECK(read->drops == snapshot.drops);
	const auto older = SessionFile::BUILDERS;
	std::memcpy(bytes.data() + 4, &older, sizeof(older));
	CHECK(!SessionFile::Decode(bytes));  // an older layout never holds one

	DropStore again;
	for (const auto& drop : read->drops) {
		again.Restore(drop);
	}
	CHECK(again.OfferCount() == 1);
	CHECK(!again.Take(3, waits));
	CHECK(again.Take(2, waits));
	CHECK(again.TakerFor(taken, 2) == 2);

	for (auto& drop : snapshot.drops) {
		drop.receiverId = 0;
	}
	CHECK(layoutOf(SessionFile::Encode(snapshot)) < SessionFile::TRADES);
}

// ---- the server ----------------------------------------------------------------------------------------------

TEST("trade: the giver is offered it, the receiver hears once it left the giver's inventory, and a third player never hears of it")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice", 0xA);
	const auto bob = JoinAs(f, 2, "Bob", 0xB);
	const auto welcome = f.Join(3, Fixture::MakeHello("Carol", 0xC));
	REQUIRE(welcome);
	StandAt(f, 1, 0, WORLD, 1000.0f, 0.0f, 0.0f);
	StandAt(f, 2, 0, WORLD, 1100.0f, 0.0f, 0.0f);
	StandAt(f, 3, 0, WORLD, 1050.0f, 0.0f, 0.0f);
	Clear(f, { 1, 2, 3 });
	auto caps = Gun(7);
	caps.base = CAPS;
	caps.count = 500;
	Report(f, 1, bob, caps);
	const auto offer = Trades(Received(f, 1));
	REQUIRE(offer.size() == 1);
	CHECK(offer[0].receiverId == bob);
	CHECK(offer[0].item.ownerId == alice);
	CHECK(offer[0].item.count == 500);
	CHECK(offer[0].item.mods == caps.mods);
	CHECK(offer[0].item.name == caps.name);
	CHECK(offer[0].item.health == caps.health);
	const auto id = offer[0].item.dropId;
	CHECK(id != 0);
	CHECK(Told(Received(f, 2)) == 0);
	Claim(f, 2, id);  // an offer is nobody's to take yet
	CHECK(Gone(Received(f, 2)).at(0).takerId == 0);

	Claim(f, 1, id, Protocol::DropClaim::kPlaced);
	CHECK(Trades(Received(f, 1)).size() == 1);
	const auto told = Trades(Received(f, 2));
	REQUIRE(told.size() == 1);
	CHECK(told[0] == offer[0]);
	CHECK(Told(Received(f, 3)) == 0);
	// Carol guesses its number.
	Claim(f, 3, id);
	CHECK(Gone(Received(f, 3)).at(0).takerId == 0);
	f.fake->Deliver(3, Protocol::Encode(Protocol::DropRecord{ welcome->sessionId, {}, {} }));
	const auto listed = Received(f, 3);
	CHECK(Trades(listed).empty());
	for (const auto& list : Decoded(listed, MT::kDropList, [](auto a_data) { return Protocol::DecodeDropList(a_data); })) {
		CHECK(list.drops.empty());
	}

	Claim(f, 2, id);
	for (const PeerId peer : { 1u, 2u }) {
		const auto gone = Gone(Received(f, peer));
		REQUIRE(gone.size() == 1);
		CHECK((gone[0] == Protocol::DropGone{ id, bob }));
	}
	CHECK(Told(Received(f, 3)) == 0);
	Claim(f, 3, id);
	CHECK(Gone(Received(f, 3)).at(0).takerId == 0);  // not even who has it
}

TEST("trade: an item given to oneself is no trade: nothing is kept, and nobody is told anything")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice", 0xA);
	JoinAs(f, 2, "Bob", 0xB);
	StandAt(f, 1, 0, WORLD, 1000.0f, 0.0f, 0.0f);
	StandAt(f, 2, 0, WORLD, 1000.0f, 0.0f, 0.0f);
	Clear(f, { 1, 2 });
	auto far = Gun(2);
	far.x = 90000.0f;  // refused for that too: each refusal must stay unsaid
	Report(f, 1, alice, Gun(1));
	Report(f, 1, alice, far);
	const auto back = Received(f, 1);
	CHECK(Told(back) == 0);
	CHECK(Count(back, MT::kTrade) == 0);  // nor an answer no game can read: Trades() would leave it out
	CHECK(Told(Received(f, 2)) == 0);
}

TEST("trade: refused to someone far away, in another space or not in the session, and past the giver's share: the item stays theirs")
{
	Fixture    f;
	JoinAs(f, 1, "Alice", 0xA);
	const auto bob = JoinAs(f, 2, "Bob", 0xB);
	StandAt(f, 1, 0, WORLD, 1000.0f, 0.0f, 0.0f);
	Clear(f, { 1, 2 });
	const auto answer = [&](std::uint32_t a_to, std::uint64_t a_nonce) {
		Report(f, 1, a_to, Gun(a_nonce));
		const auto got = Trades(Received(f, 1));
		REQUIRE(got.size() == 1);
		CHECK(got[0].item.nonce == a_nonce);
		CHECK(got[0].receiverId == a_to);
		return got[0].item.dropId;
	};
	CHECK(answer(bob, 1) == 0);  // he never said where he is
	StandAt(f, 2, 0, WORLD, 3100.0f, 0.0f, 0.0f);
	CHECK(answer(bob, 2) == 0);
	CHECK(answer(bob + 50, 3) == 0);
	StandAt(f, 2, 0, WORLD, 3000.0f, 0.0f, 0.0f);
	CHECK(answer(bob, 4) != 0);
	CHECK(f.LoggedCount("item given from far away") == 1);
	CHECK(Told(Received(f, 2)) == 0);
	f.HoldClock();
	StandAt(f, 2, 0x0001F2A5, 0, 1000.0f, 0.0f, 0.0f);
	Sync(f, 2);
	f.Advance(31s);
	CHECK(answer(bob, 5) == 0);  // the same coordinates, another space
	StandAt(f, 2, 0, WORLD, 1000.0f, 0.0f, 0.0f);
	for (std::uint64_t n = 6; n < 5 + DropStore::Limits{}.perOwner; ++n) {
		Report(f, 1, bob, Gun(n));
	}
	Clear(f, { 1 });
	CHECK(answer(bob, 50000) == 0);
}

TEST("trade: the giver takes back what waits, and a take the receiver's game couldn't finish waits, told to the giver alone")
{
	Fixture f;
	f.HoldClock();
	Game    alice{ .peer = 1, .name = "Alice", .identity = 0xA };
	alice.Join(f);
	const auto bob = JoinAs(f, 2, "Bob", 0xB);
	StandAt(f, 2, 0, WORLD, 1000.0f, 0.0f, 0.0f);
	Clear(f, { 1, 2 });
	alice.world.has = { 1, 2 };
	alice.Give(f, bob, 1);
	alice.Give(f, bob, 2);
	alice.Pump(f);
	alice.Pump(f);
	const auto told = Trades(Received(f, 2));
	REQUIRE(told.size() == 2);
	Claim(f, 2, told[0].item.dropId);
	CHECK(Gone(Received(f, 2)).size() == 1);
	alice.Pump(f);
	Claim(f, 2, told[0].item.dropId, Protocol::DropClaim::kGiveBack);
	CHECK(Told(Received(f, 2)) == 0);
	CHECK(Trades(Received(f, 1)).size() == 1);
	for (const auto& trade : told) {
		Claim(f, 1, trade.item.dropId);
	}
	alice.Pump(f);
	CHECK((alice.world.has == std::set<std::uint64_t>{ 1, 2 }));
	CHECK(Gone(Received(f, 2)).size() == 2);
}

TEST("trade: what waits for a friend who left is theirs when they come back, after the host's server restarts too")
{
	const TempSessionFile file;
	Server::Options       options;
	options.sessionFile = file.path.string();
	Game alice{ .peer = 1, .name = "Alice", .identity = 0xA };
	Game bob{ .peer = 2, .name = "Bob", .identity = 0xB };
	alice.world.has = { 1 };
	{
		Fixture f{ options };
		f.HoldClock();
		alice.Join(f);
		bob.Join(f);
		Clear(f, { 1, 2 });
		alice.Give(f, bob.id, 1);
		Sync(f, 1);
		f.fake->Drop(2);
		alice.Pump(f);
		Sync(f, 1);
	}  // stopping saves
	Fixture f{ options };
	f.HoldClock();
	alice.Join(f);
	bob.Join(f);
	for (int i = 0; i < 4; ++i) {
		alice.Pump(f);
		bob.Pump(f);
	}
	CHECK(alice.world.has.empty());
	CHECK((bob.world.has == std::set<std::uint64_t>{ 1 }));
}

TEST("trade: a giver who loads a save from before giving has it back, and the friend it waited for hears it is gone")
{
	Fixture f;
	f.HoldClock();
	Game alice{ .peer = 1, .name = "Alice", .identity = 0xA };
	alice.Join(f);
	const auto bob = JoinAs(f, 2, "Bob", 0xB);
	const auto carol = JoinAs(f, 3, "Carol", 0xC);
	REQUIRE(carol != 0);
	StandAt(f, 2, 0, WORLD, 1000.0f, 0.0f, 0.0f);
	Clear(f, { 1, 2, 3 });
	alice.world.has = { 1 };
	alice.save = alice.world;
	alice.Give(f, bob, 1);
	alice.Pump(f);
	const auto told = Trades(Received(f, 2));
	REQUIRE(told.size() == 1);
	alice.Load(f);
	const auto gone = Gone(Received(f, 2));
	REQUIRE(gone.size() == 1);
	CHECK((gone[0] == Protocol::DropGone{ told[0].item.dropId, 0 }));
	CHECK(Told(Received(f, 3)) == 0);
	CHECK((alice.world.has == std::set<std::uint64_t>{ 1 }));
}

TEST("trade: an offer is in the session file at once, so a server that dies before the giver's word loses nothing")
{
	const TempSessionFile file;
	Server::Options       options;
	options.sessionFile = file.path.string();
	Fixture f{ options };
	JoinAs(f, 1, "Alice", 0xA);
	const auto bob = JoinAs(f, 2, "Bob", 0xB);
	StandAt(f, 1, 0, WORLD, 1000.0f, 0.0f, 0.0f);
	StandAt(f, 2, 0, WORLD, 1000.0f, 0.0f, 0.0f);
	Report(f, 1, bob, Gun(1));
	Sync(f, 1);
	const auto until = std::chrono::steady_clock::now() + 5s;  // well before the file is written anyway
	bool       kept = false;
	while (!kept && std::chrono::steady_clock::now() < until) {
		if (const auto bytes = ReadBytes(file.path); !bytes.empty()) {
			const auto read = SessionFile::Decode(bytes);
			kept = read && read->drops.size() == 1 && read->drops[0].receiverId == bob && read->drops[0].takerId == Protocol::DROP_OFFERED;
		}
		std::this_thread::sleep_for(20ms);
	}
	CHECK(kept);
}

TEST("trade: a record that waits its turn knows what was given and taken since: nothing lies there twice or goes missing")
{
	Fixture f;
	f.HoldClock();
	Game alice{ .peer = 1, .name = "Alice", .identity = 0xA };
	alice.Join(f);
	Game bob{ .peer = 2, .name = "Bob", .identity = 0xB };
	bob.Join(f);
	Clear(f, { 1, 2 });
	alice.world.has = { 1, 2 };
	// Each game's second record in a row waits; meanwhile one item is given and taken, and one given and taken back.
	const auto record = [&](const Game& a_game) {
		f.fake->Deliver(a_game.peer, Protocol::Encode(Protocol::DropRecord{ a_game.session, {}, {} }));
	};
	f.Advance(1s);
	for (const auto* game : { &alice, &bob }) {
		record(*game);
		record(*game);
	}
	alice.Give(f, bob.id, 1);
	alice.Pump(f);
	bob.Pump(f);
	bob.Pump(f);
	alice.Give(f, bob.id, 2);
	alice.Pump(f);
	REQUIRE(alice.world.has.empty());
	REQUIRE((bob.world.has == std::set<std::uint64_t>{ 1 }));
	Clear(f, { 1, 2 });
	f.Advance(1s);
	f.fake->Settle();
	std::this_thread::sleep_for(100ms);  // its tick
	CHECK(Told(Received(f, 1)) == 0);
	CHECK(Told(Received(f, 2)) == 0);
}

TEST("trade: a record settled between the offer and the giver's answer leaves the item waiting for its receiver")
{
	Fixture f;
	f.HoldClock();
	Game alice{ .peer = 1, .name = "Alice", .identity = 0xA };
	alice.Join(f);
	Game bob{ .peer = 2, .name = "Bob", .identity = 0xB };
	bob.Join(f);
	Clear(f, { 1, 2 });
	alice.world.has = { 1 };
	f.Advance(1s);
	for (int i = 0; i < 2; ++i) {  // the second waits
		f.fake->Deliver(alice.peer, Protocol::Encode(Protocol::DropRecord{ alice.session, {}, {} }));
	}
	alice.Give(f, bob.id, 1);
	f.fake->Settle();  // the offer is on its way to her
	f.Advance(1s);
	std::this_thread::sleep_for(100ms);  // its tick: the record is settled
	alice.Pump(f);
	bob.Pump(f);
	bob.Pump(f);
	CHECK(alice.world.has.empty());
	CHECK((bob.world.has == std::set<std::uint64_t>{ 1 }));
}

// Two friends each give the other an item at once. Before each step a link goes, or a save from before it all is loaded, on
// either side, and once more at any later step: whatever happened, each item is in one inventory. The one exception is
// the drops' own: a giver who loads a save from before giving has the item again, and so has the friend who took it.
TEST("trade: a link that goes or an old save loaded at any two steps, on either side, loses nothing and doubles nothing")
{
	enum class What
	{
		kNothing,
		kLink,
		kLoad,
		kLinkAndLoad,
	};
	constexpr int STEPS = 9;
	std::size_t   runs = 0, doubled = 0;
	Fixture       f;
	f.HoldClock();
	Game alice{ .peer = 1, .name = "Alice", .identity = 0xA };
	Game bob{ .peer = 2, .name = "Bob", .identity = 0xB };
	alice.Join(f);
	bob.Join(f);
	JoinAs(f, 3, "Carol", 0xC);
	StandAt(f, 3, 0, WORLD, 1000.0f, 0.0f, 0.0f);
	const auto settle = [&] {
		for (int quiet = 0, i = 0; quiet < 2; ++i) {
			REQUIRE(i < 50);  // no end to it
			const bool a = alice.Pump(f), b = bob.Pump(f);
			quiet = a || b ? 0 : quiet + 1;
		}
	};
	settle();
	std::uint64_t nonce = 0;
	const auto    run = [&](int a_first, What a_one, bool a_oneIsBob, int a_second, What a_two, bool a_twoIsBob) {
		const std::uint64_t gun = ++nonce, armor = ++nonce;
		alice.world.has = { gun };
		bob.world.has = { armor };
		alice.save = alice.world;
		bob.save = bob.world;
		std::size_t mayDouble = 0;
		const auto  happen = [&](What a_what, Game& a_who, Game& a_other, std::uint64_t a_own) {
			if (a_what == What::kLoad || a_what == What::kLinkAndLoad) {
				// Their own item is with the friend, or on its way there with the server's yes.
				mayDouble += a_other.world.has.contains(a_own) || !a_who.world.has.contains(a_own) ? 1 : 0;
			}
			if (a_what == What::kLinkAndLoad) {
				a_who.world = a_who.save;
			}
			if (a_what == What::kLink || a_what == What::kLinkAndLoad) {
				a_who.Relink(f);
			} else if (a_what == What::kLoad) {
				a_who.Load(f);
			}
		};
		for (int step = 0; step < STEPS; ++step) {
			if (step == a_first) {
				a_oneIsBob ? happen(a_one, bob, alice, armor) : happen(a_one, alice, bob, gun);
			}
			if (step == a_second) {
				a_twoIsBob ? happen(a_two, bob, alice, armor) : happen(a_two, alice, bob, gun);
			}
			if (step == 0) {
				alice.Give(f, bob.id, gun);
			} else if (step == 1) {
				bob.Give(f, alice.id, armor);
			} else {
				step % 2 == 0 ? alice.Pump(f) : bob.Pump(f);
			}
		}
		settle();
		++runs;
		for (const auto item : { gun, armor }) {
			const auto held = alice.world.has.count(item) + bob.world.has.count(item);
			CHECK(held >= 1);
			if (held == 2) {
				++doubled;
				CHECK(mayDouble != 0);
			}
		}
		if (a_one == What::kNothing) {
			CHECK(alice.world.has.contains(armor));
			CHECK(bob.world.has.contains(gun));
		}
	};
	run(-1, What::kNothing, false, -1, What::kNothing, false);
	for (int first = 0; first < STEPS; ++first) {
		for (const auto one : { What::kLink, What::kLoad, What::kLinkAndLoad }) {
			for (const bool oneIsBob : { false, true }) {
				run(first, one, oneIsBob, -1, What::kNothing, false);
				for (int second = first; one != What::kLinkAndLoad && second < STEPS; ++second) {
					for (const auto two : { What::kLink, What::kLoad }) {
						for (const bool twoIsBob : { false, true }) {
							run(first, one, oneIsBob, second, two, twoIsBob);
						}
					}
				}
			}
		}
	}
	CHECK(runs > 700);
	CHECK(doubled != 0);  // the exception is there, so the runs reach it
	const auto carol = Received(f, 3);
	CHECK(Trades(carol).empty());
	CHECK(Gone(carol).empty());
}
