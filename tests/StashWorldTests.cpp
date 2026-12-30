// What our world knows for the one pile besides its count (src/game/StashWorld.h): changes that wait for their container, which
// containers only the session changed, whether two worlds come from one save, and the co-save's record of it.

#include "ServerFixture.h"

#include "game/StashWorld.h"

#include <array>
#include <limits>

namespace
{
	using namespace TestServer;
	using Protocol::WorldOrigin;
	using StashWorld::Key;

	constexpr std::uint32_t CHEST = 0x0001'2345;
	constexpr std::uint32_t DESK = 0x0001'2346;
	constexpr std::uint32_t WATER = 0x0004'835D;
	constexpr std::uint32_t TAPE = 0x0004'8360;

	struct World
	{
		StashWorld::Later           later;
		std::map<Key, std::int64_t> holds;
		std::map<Key, std::int64_t> shorts;
		std::set<std::uint32_t>     here;
		std::int64_t                most = std::numeric_limits<std::int64_t>::max();  // the game puts no more than this at once

		StashWorld::MoveFn Move()
		{
			return [this](std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count) {
				auto&      have = holds[{ a_container, a_item }];
				const auto done = a_count < 0 ? -(std::min)(have, -a_count) : (std::min)(a_count, most);
				have += done;
				return done;
			};
		}
		StashWorld::ShortFn Short()
		{
			return [this](std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_missing) { shorts[{ a_container, a_item }] += a_missing; };
		}
		std::int64_t Change(std::uint32_t a_container, std::uint32_t a_item, std::int64_t a_count)
		{
			return later.Change(a_container, a_item, a_count, here.contains(a_container), Move(), Short());
		}
		void Settle()
		{
			later.Settle([this](std::uint32_t a_container) { return here.contains(a_container); }, Move(), Short());
		}
	};
}

TEST("stash world: at a container that is here a change is made at once, a take no more than there is")
{
	World w;
	w.here = { CHEST };
	CHECK(w.Change(CHEST, WATER, 5) == 5);
	CHECK(w.Change(CHEST, WATER, -2) == -2);
	CHECK(w.Change(CHEST, WATER, -9) == -3);
	CHECK((w.holds[{ CHEST, WATER }] == 0));
	CHECK(w.later.Empty());
	CHECK(w.shorts.empty());
}

TEST("stash world: elsewhere it counts as made, waits, and is made once the container is here, and only there")
{
	World w;
	CHECK(w.Change(CHEST, WATER, 5) == 5);
	CHECK(w.Change(DESK, WATER, 1) == 1);
	CHECK(w.Change(CHEST, WATER, -2) == -2);
	CHECK(w.Change(CHEST, TAPE, 4) == 4);
	CHECK(w.Change(CHEST, TAPE, -4) == -4);  // comes to nothing
	CHECK(w.later.Waiting().size() == 2);
	w.Settle();
	CHECK(w.holds.empty());
	w.here = { CHEST };
	w.Settle();
	CHECK((w.holds[{ CHEST, WATER }] == 3));
	CHECK(!w.holds.contains({ DESK, WATER }));
	CHECK(w.later.Waiting().size() == 1);
	w.Settle();
	CHECK((w.holds[{ CHEST, WATER }] == 3));  // once
	w.here = { DESK };
	w.Settle();
	CHECK((w.holds[{ DESK, WATER }] == 1));
	CHECK(w.later.Empty());
	CHECK(w.shorts.empty());
}

TEST("stash world: a take that waited and finds fewer says how many, and a change made meanwhile goes with it")
{
	World w;
	w.holds[{ CHEST, WATER }] = 1;
	CHECK(w.Change(CHEST, WATER, -3) == -3);
	w.here = { CHEST };
	w.Settle();
	CHECK((w.shorts[{ CHEST, WATER }] == 2));
	CHECK((w.holds[{ CHEST, WATER }] == 0));

	World put;  // a put that comes as the container is here pays the take that waited
	CHECK(put.Change(CHEST, WATER, -3) == -3);
	put.here = { CHEST };
	CHECK(put.Change(CHEST, WATER, 5) == 5);
	CHECK((put.holds[{ CHEST, WATER }] == 2));
	CHECK(put.shorts.empty());

	World take;  // a take that comes then answers for its own, and the one that waited for the rest
	take.holds[{ CHEST, WATER }] = 1;
	CHECK(take.Change(CHEST, WATER, -3) == -3);
	take.here = { CHEST };
	CHECK(take.Change(CHEST, WATER, -2) == 0);
	CHECK((take.shorts[{ CHEST, WATER }] == 2));
	CHECK((take.holds[{ CHEST, WATER }] == 0));
}

TEST("stash world: what the game won't put in at once waits on")
{
	World w;
	w.here = { CHEST };
	w.most = 10;
	CHECK(w.Change(CHEST, WATER, 25) == 25);
	CHECK((w.holds[{ CHEST, WATER }] == 10));
	w.Settle();
	w.Settle();
	CHECK((w.holds[{ CHEST, WATER }] == 25));
	w.Settle();
	CHECK((w.holds[{ CHEST, WATER }] == 25));
	CHECK(w.later.Empty());
}

TEST("stash world: the last container there can be is settled too")
{
	constexpr auto LAST = std::numeric_limits<std::uint32_t>::max();
	World          w;
	w.Change(LAST, WATER, 2);
	w.Change(CHEST, WATER, 1);
	w.here = { LAST, CHEST };
	w.Settle();
	CHECK((w.holds[{ LAST, WATER }] == 2));
	CHECK((w.holds[{ CHEST, WATER }] == 1));
	CHECK(w.later.Empty());
}

TEST("stash world: a container only the session changed is nobody's, until our player moves something there")
{
	StashWorld::Untouched u;
	CHECK(!u.Used(CHEST, false));
	u.SessionChanges(CHEST, false);
	CHECK(!u.Used(CHEST, true));
	u.SessionChanges(CHEST, true);
	CHECK(!u.Used(CHEST, true));
	u.PlayerMoved(CHEST);
	CHECK(u.Used(CHEST, true));
	u.SessionChanges(CHEST, true);  // our player's by now, whatever the session does
	CHECK(u.Used(CHEST, true));
	u.SessionChanges(DESK, true);  // changed before the session ever did
	CHECK(u.Used(DESK, true));
}

TEST("stash world: two worlds are apart only when each says whose it is and they have nobody in common")
{
	const WorldOrigin ours{ 1, { 10, 11 } };
	CHECK(StashWorld::Related(ours, std::nullopt));
	CHECK(!StashWorld::Related(ours, WorldOrigin{ 2, { 20 } }));
	CHECK(StashWorld::Related(ours, WorldOrigin{ 2, { 20, 11 } }));
	CHECK(StashWorld::Related(ours, WorldOrigin{ 1, { 20 } }));
	CHECK(StashWorld::Related(ours, WorldOrigin{ 0, { 20 } }));
	CHECK(StashWorld::Related(ours, WorldOrigin{ 2, {} }));
	CHECK(StashWorld::Related(WorldOrigin{ 1, {} }, WorldOrigin{ 2, { 20 } }));
}

TEST("stash world: the characters are kept once each, the first always")
{
	std::vector<std::uint32_t> ids;
	StashWorld::PlayedAs(ids, 0);
	CHECK(ids.empty());
	for (std::uint32_t id = 1; id <= Protocol::MAX_ORIGIN_CHARACTERS + 3; ++id) {
		StashWorld::PlayedAs(ids, id);
		StashWorld::PlayedAs(ids, id);
	}
	CHECK(ids.size() == Protocol::MAX_ORIGIN_CHARACTERS);
	CHECK(ids.front() == 1);
	CHECK(ids.back() == Protocol::MAX_ORIGIN_CHARACTERS + 3);
}

TEST("stash world: what the session put into our copy is counted, and only what the host's copy gave back out is ours alone")
{
	StashWorld::Mirrored m;
	const Key            key{ CHEST, WATER };
	m.Moved(key, -2, true);  // our own things: nothing of the session's
	CHECK(m.All().empty());
	m.Moved(key, 4, false);
	m.Moved(key, 3, true);
	CHECK(m.Of(key) == 7);
	m.Moved(key, -2, false);
	CHECK(m.Of(key) == 5);
	m.Unput(key, 1, false);  // another friend's, out of the host's copy: ours has it still
	CHECK(m.Of(key) == 5);
	CHECK(m.Now(key) == 4);
	m.Unput(key, 9, true);  // no more than our player put there
	CHECK(m.Of(key) == 2);
	CHECK(m.Now(key) == 0);
	m.Unput(key, 1, true);
	CHECK(m.Of(key) == 2);
	m.Moved(key, -5, true);
	CHECK(m.All().empty());

	m.Moved(key, 4, true);  // the host takes them out, and puts them back: the log has 4 of ours in, net
	m.Moved(key, -4, false);
	CHECK(m.Of(key) == 0);
	m.Moved(key, 4, false);
	m.Unput(key, 4, true);
	CHECK(m.Of(key) == 0);
	m.Unput({ DESK, WATER }, 1, true);
	CHECK(m.All().empty());

	// The session's log says how many at least: more than we counted counts, fewer changes nothing, and it is nobody's to take.
	m.AtLeast(key, 3);
	CHECK(m.Of(key) == 3);
	CHECK(m.Now(key) == 0);
	m.AtLeast(key, 2);
	m.AtLeast({ DESK, WATER }, 0);
	CHECK(m.Of(key) == 3);
	m.Moved(key, -3, true);
	CHECK(m.All().empty());

	// Another session: what is there from the last one is still in more copies than ours, and no friend's to take.
	m.Play(1);
	m.Moved(key, 4, true);
	m.Play(1);
	CHECK(m.Now(key) == 4);
	m.Play(2);
	CHECK(m.Of(key) == 4);
	CHECK(m.Now(key) == 0);
	m.Unput(key, 4, true);
	CHECK(m.Of(key) == 4);
}

TEST("stash world: the record reads back, forms follow the load order, and a bad one is none")
{
	const auto same = [](std::uint32_t a_id) { return std::optional{ a_id }; };
	const StashWorld::Record record{ { 10, 11 }, { CHEST, DESK }, { { { CHEST, WATER }, -3 }, { { DESK, TAPE }, 70000 } }, { { { CHEST, TAPE }, { 5, 2, 3 } }, { { DESK, WATER }, { 0, 1 } } }, 0x1234'5678'9ABC };
	const auto bytes = StashWorld::Encode(record);
	CHECK(StashWorld::Decode(bytes, same) == record);
	CHECK(bytes.size() <= StashWorld::MAX_LENGTH);
	CHECK((StashWorld::Decode(StashWorld::Encode({}), same) == StashWorld::Record{}));

	const auto moved = StashWorld::Decode(bytes, [](std::uint32_t a_id) { return a_id == DESK ? std::nullopt : std::optional{ a_id + 0x0100'0000 }; });
	REQUIRE(moved);
	CHECK((moved->characters == record.characters));  // no forms
	CHECK((moved->untouched == std::set<std::uint32_t>{ CHEST + 0x0100'0000 }));
	CHECK((moved->waiting == std::map<Key, std::int64_t>{ { { CHEST + 0x0100'0000, WATER + 0x0100'0000 }, -3 } }));

	CHECK((moved->mirrored == std::map<Key, StashWorld::Mirrored::Count>{ { { CHEST + 0x0100'0000, TAPE + 0x0100'0000 }, { 5, 2, 3 } } }));

	// Version 1 had no counts of the session's puts.
	auto older = record;
	older.mirrored.clear();
	older.mirroredSession = 0;
	auto first = StashWorld::Encode(older);
	first.resize(first.size() - 12);
	CHECK(StashWorld::Decode(first, same, StashWorld::VERSION_1) == older);
	CHECK(!StashWorld::Decode(first, same));
	CHECK(!StashWorld::Decode(bytes, same, StashWorld::VERSION_1));
	CHECK(!StashWorld::Decode(bytes, same, StashWorld::VERSION + 1));

	for (std::size_t n = 0; n < bytes.size(); ++n) {
		CHECK(!StashWorld::Decode(std::span{ bytes }.first(n), same));
	}
	auto longer = bytes;
	longer.push_back(0);
	CHECK(!StashWorld::Decode(longer, same));
	auto many = bytes;
	many[3] = 0x7F;  // a count no record has
	CHECK(!StashWorld::Decode(many, same));
	StashWorld::Record huge;
	huge.waiting[{ CHEST, WATER }] = std::numeric_limits<std::int64_t>::min();
	CHECK(!StashWorld::Decode(StashWorld::Encode(huge), same));
}

TEST("stash world: the message reads back, and a bad one is none")
{
	const WorldOrigin origin{ 0x1122'3344'5566'7788, { 10, 11 } };
	CHECK(Protocol::DecodeWorldOrigin(Protocol::Encode(origin)) == origin);
	CHECK((Protocol::DecodeWorldOrigin(Protocol::Encode(WorldOrigin{ 1, {} })) == WorldOrigin{ 1, {} }));
	CHECK(!Protocol::DecodeWorldOrigin(Protocol::Encode(WorldOrigin{ 1, { 0 } })));
	CHECK(!Protocol::DecodeWorldOrigin(Protocol::Encode(WorldOrigin{ 1, { 5, 5 } })));
	auto cut = Protocol::Encode(origin);
	cut.pop_back();
	CHECK(!Protocol::DecodeWorldOrigin(cut));
}

TEST("stash world: the server hands the host's origin to the friends who said theirs, now and later, and no friend's to anybody")
{
	constexpr std::uint64_t HOST = 0x0000'A11C'E000'0001;
	Server::Options         options;
	options.hostIdentity = HOST;
	Fixture f{ options };
	f.fake->SetLocal(1);
	REQUIRE(f.Join(1, Fixture::MakeHello("Host", HOST)));
	REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
	REQUIRE(f.Join(3, Fixture::MakeHello("Carol")));
	const auto told = [&](PeerId a_peer) {
		Sync(f, a_peer);
		std::vector<WorldOrigin> out;
		for (const auto& packet : f.fake->Take(a_peer)) {
			if (Protocol::PeekType(packet) == MT::kWorldOrigin) {
				const auto origin = Protocol::DecodeWorldOrigin(packet);
				REQUIRE(origin);
				out.push_back(*origin);
			}
		}
		return out;
	};
	const WorldOrigin host{ 1, { 10 } };
	f.fake->Deliver(2, Protocol::Encode(WorldOrigin{ 2, { 20 } }));
	CHECK(told(2).empty());  // the host's game said nothing yet
	f.fake->Deliver(1, Protocol::Encode(host));
	CHECK(told(1).empty());
	CHECK((told(2) == std::vector{ host }));
	CHECK(told(3).empty());
	f.fake->Deliver(3, Protocol::Encode(WorldOrigin{ 3, { 30 } }));
	CHECK((told(3) == std::vector{ host }));
	CHECK(told(1).empty());
	CHECK(told(2).empty());
	const WorldOrigin loaded{ 4, { 10, 12 } };  // the host loads another save
	f.fake->Deliver(1, Protocol::Encode(loaded));
	CHECK(told(1).empty());
	CHECK((told(2) == std::vector{ loaded }));
	CHECK((told(3) == std::vector{ loaded }));
}
