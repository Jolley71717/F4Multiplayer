// Which of the session's numbered container changes a player's world has (ContainerLedger), alone and
// between two or three players' games and a real server (LootGame.h).

#include "ChestWorld.h"
#include "LootGame.h"

#include <filesystem>
#include <format>
#include <random>
#include <string_view>

using namespace std::chrono_literals;
using ContainerLedger::Ledger;
using LootTest::Clock;
using LootTest::Game;
using TestServer::Fixture;
using TestServer::MT;

namespace
{
	constexpr std::uint32_t CHEST = 0x0002C001;
	constexpr std::uint32_t SAFE = 0x0002C002;
	constexpr std::uint32_t STIMPAK = 0x00023736;
	constexpr std::uint32_t AMMO = 0x0001F278;
	constexpr std::uint32_t CAPS = 0x0000000F;
	constexpr std::uint32_t RAIDER = 0x0001F001;
	constexpr std::uint32_t SETTLER = 0x0001F002;
	constexpr std::uint32_t FRIEND = 7;

	Protocol::IndexedContainerChange Change(std::uint32_t a_index, std::uint32_t a_player = FRIEND, std::int32_t a_count = -1)
	{
		return { a_index, a_player, { CHEST, STIMPAK, a_count } };
	}

	std::vector<std::uint32_t> Indices(const std::vector<ContainerLedger::Ready>& a_ready)
	{
		std::vector<std::uint32_t> out;
		for (const auto& ready : a_ready) {
			out.push_back(ready.change.index);
		}
		return out;
	}

	// A WorldState's container changes, from a_first to a_end (exclusive).
	std::vector<Protocol::IndexedContainerChange> Range(std::uint32_t a_first, std::uint32_t a_end)
	{
		std::vector<Protocol::IndexedContainerChange> out;
		for (auto i = a_first; i < a_end; ++i) {
			out.push_back(Change(i));
		}
		return out;
	}

	// Collects what a Receiver hands to the world.
	struct Applied
	{
		std::vector<std::uint32_t> indices;
		ContainerLedger::Receiver::Apply Fn()
		{
			return [this](const Protocol::IndexedContainerChange& a_change) { indices.push_back(a_change.index); };
		}
	};

	std::vector<std::uint32_t> Iota(std::uint32_t a_first, std::uint32_t a_end)
	{
		std::vector<std::uint32_t> out;
		for (auto i = a_first; i < a_end; ++i) {
			out.push_back(i);
		}
		return out;
	}
}

// ---- the numbering alone -------------------------------------------------------------------------

TEST("container ledger: a friend's loot made while our save loads goes in after the changes before it, once")
{
	// Saved at #100; a friend looted #100..#150 (we had them, then reloaded); #151 came live during the load.
	const Clock::time_point t0{};
	ContainerLedger::Receiver receiver;
	receiver.OnWelcome(1, 1);
	receiver.Load(1, 100);
	(void)receiver.Request(t0);
	Applied applied;
	receiver.Live(Change(151), t0, applied.Fn());
	CHECK(applied.indices.empty());
	CHECK(receiver.Numbers().Waiting() == 1);

	CHECK(receiver.CatchUp(100, Range(100, 152), t0, applied.Fn()) == 0);
	CHECK(applied.indices == Iota(100, 152));
	CHECK(receiver.Numbers().Next() == 152);
	CHECK(receiver.Numbers().Waiting() == 0);
	CHECK(receiver.Numbers().Stats().duplicates == 1);  // the reply's #151
}

TEST("container ledger: our own move comes back as undone by a load whichever way its echo comes, and as ours when made after it")
{
	// The echo of a move made before a load can arrive live after it (the move went out ahead of the
	// load's request), or in the catch-up. Either way the loaded world lacks it: counted once.
	const Clock::time_point t0{};
	const Protocol::ContainerChange deposit{ CHEST, CAPS, 100 };
	ContainerLedger::Receiver receiver;
	receiver.OnWelcome(1, 1);
	receiver.Reported(deposit);
	receiver.Load(1, 0);  // a save from before it
	(void)receiver.Request(t0);
	Applied applied;
	receiver.Live({ 0, 1, deposit }, t0, applied.Fn());
	CHECK(receiver.CatchUp(0, { { 0, 1, deposit } }, t0, applied.Fn()) == 0);
	CHECK(receiver.OwnSkipped() == 1);

	// A move made in the loaded world is in it: not counted, live or (a gap asked for again) caught up.
	const Protocol::ContainerChange take{ CHEST, CAPS, -40 };
	receiver.Reported(take);
	receiver.Live({ 1, 1, take }, t0, applied.Fn());
	receiver.Reported(take);
	CHECK(receiver.CatchUp(2, { { 2, 1, take } }, t0, applied.Fn()) == 0);
	CHECK(receiver.OwnSkipped() == 1);
	CHECK(applied.indices.empty());

	// A friend then takes what the undone deposit put in: they have it, and so do we.
	receiver.Live({ 3, FRIEND, { CHEST, CAPS, -60 } }, t0, applied.Fn());
	CHECK(receiver.DupRisk() == 1);
	CHECK(applied.indices == std::vector<std::uint32_t>{ 3 });
}

TEST("container ledger: a change below the next one, or one already waiting, is dropped")
{
	Ledger ledger;
	ledger.Restart(10);
	const Clock::time_point t0{};
	CHECK(ledger.Offer(Change(9), false, t0).empty());
	CHECK(ledger.Offer(Change(12), false, t0).empty());
	CHECK(ledger.Offer(Change(12), true, t0).empty());
	CHECK(ledger.Stats().duplicates == 2);
	CHECK(Indices(ledger.Offer(Change(10), false, t0)) == std::vector<std::uint32_t>{ 10 });
	CHECK(Indices(ledger.Offer(Change(11), false, t0)) == (std::vector<std::uint32_t>{ 11, 12 }));
	CHECK(Indices(ledger.Offer(Change(10), false, t0)).empty());
	CHECK(ledger.Next() == 13);
}

TEST("container ledger: a second gap over the first fills in order as the missing ones come")
{
	Ledger ledger;
	const Clock::time_point t0{};
	CHECK(ledger.Offer(Change(2), false, t0).empty());
	CHECK(ledger.Offer(Change(5), false, t0).empty());
	CHECK(ledger.Offer(Change(4), false, t0).empty());
	CHECK(Indices(ledger.Offer(Change(0), false, t0)) == std::vector<std::uint32_t>{ 0 });
	CHECK(Indices(ledger.Offer(Change(1), false, t0)) == (std::vector<std::uint32_t>{ 1, 2 }));
	CHECK(Indices(ledger.Offer(Change(3), false, t0)) == (std::vector<std::uint32_t>{ 3, 4, 5 }));
	CHECK(ledger.Waiting() == 0);
	CHECK(ledger.Stats().gaps == 1);  // one stretch of waiting, however many holes it had
}

TEST("container ledger: past the bound the newest waiting change is let go, and the next one we lack never moves")
{
	Ledger ledger;
	const Clock::time_point t0{};
	for (std::uint32_t i = 1; i <= Ledger::MAX_AHEAD; ++i) {
		CHECK(ledger.Offer(Change(i * 2), false, t0).empty());
	}
	CHECK(ledger.Waiting() == Ledger::MAX_AHEAD);
	CHECK(ledger.Offer(Change(Ledger::MAX_AHEAD * 2 + 2), false, t0).empty());  // newer than all: let go
	CHECK(ledger.Offer(Change(3), false, t0).empty());                          // older: the newest makes room
	CHECK(ledger.Waiting() == Ledger::MAX_AHEAD);
	CHECK(ledger.Stats().droppedAhead == 2);
	CHECK(ledger.Next() == 0);
	CHECK(Indices(ledger.Offer(Change(0), false, t0)) == std::vector<std::uint32_t>{ 0 });
	CHECK(Indices(ledger.Offer(Change(1), false, t0)) == (std::vector<std::uint32_t>{ 1, 2, 3, 4 }));
}

TEST("container ledger: a gap is asked for again only after 15 s without a change, then 30, then every 60")
{
	Ledger ledger;
	const Clock::time_point t0{};
	ledger.Offer(Change(3), false, t0);
	CHECK(!ledger.Due(t0 + 14s));
	CHECK(ledger.Due(t0 + 15s));
	CHECK(!ledger.Due(t0 + 44s));
	CHECK(ledger.Due(t0 + 45s));
	CHECK(!ledger.Due(t0 + 104s));
	CHECK(ledger.Due(t0 + 105s));
	CHECK(!ledger.Due(t0 + 164s));
	CHECK(ledger.Due(t0 + 165s));
	CHECK(ledger.Stats().asked == 4);
	CHECK(ledger.Next() == 0);  // asking never skips anything

	// A chunk arriving is progress: the clock starts again.
	ledger.OnChunk(0, 0, t0 + 200s);
	CHECK(!ledger.Due(t0 + 259s));
	CHECK(ledger.Due(t0 + 260s));

	// Filled: nothing to ask for, and the next gap starts at 15 s again.
	CHECK(Indices(ledger.Offer(Change(0), false, t0 + 300s)) == std::vector<std::uint32_t>{ 0 });
	ledger.Offer(Change(1), false, t0 + 300s);
	ledger.Offer(Change(2), false, t0 + 300s);
	CHECK(ledger.Waiting() == 0);
	CHECK(!ledger.Due(t0 + 1000s));
	ledger.Offer(Change(9), false, t0 + 1000s);
	CHECK(ledger.Due(t0 + 1015s));
}

TEST("container ledger: a server log shorter than our world's counts again from its end, only when it answers our request")
{
	const Clock::time_point t0{};
	Ledger ledger;
	ledger.Restart(165);
	// Nobody asked: a WorldState starting lower moves nothing back.
	CHECK(ledger.OnChunk(120, 0, t0) == 0);
	CHECK(ledger.Next() == 165);

	// Asked from 165, answered from 120 with nothing: the host's game lost 45.
	ledger.OnRequest(165, t0);
	ledger.Offer(Change(170), false, t0);
	CHECK(ledger.OnChunk(120, 0, t0) == 45);
	CHECK(ledger.Next() == 120);
	CHECK(ledger.Waiting() == 0);
	CHECK(ledger.Stats().rewinds == 1);
	CHECK(Indices(ledger.Offer(Change(120), false, t0)) == std::vector<std::uint32_t>{ 120 });

	// Answered where we asked: nothing to do. And the answer is used up: a second chunk can't rewind.
	ledger.OnRequest(121, t0);
	CHECK(ledger.OnChunk(121, 0, t0) == 0);
	CHECK(ledger.OnChunk(100, 0, t0) == 0);
	CHECK(ledger.Next() == 121);

	// A reply that starts lower but has changes is another session's full list, not a short log.
	ledger.OnRequest(121, t0);
	CHECK(ledger.OnChunk(0, 5, t0) == 0);
	CHECK(ledger.Next() == 121);
}

TEST("container ledger: a different session starts our world from nothing; the same one keeps its count")
{
	ContainerLedger::Receiver receiver;
	receiver.Load(5, 40);
	CHECK(!receiver.OnWelcome(5, 2));
	CHECK(receiver.Point().containerFrom == 40);
	CHECK(receiver.OnWelcome(6, 3));
	CHECK(receiver.Point().containerFrom == 0);
	CHECK(receiver.Point().sessionId == 6);
	CHECK(!receiver.Ours(2));
	CHECK(receiver.Ours(3));
}

// ---- two and three games, a real server -------------------------------------------------------------

namespace
{
	using LootTest::IsType;

	// A session file of this run's own: test runs (several at once on one machine) don't share one.
	std::string SessionPath(std::string_view a_name)
	{
		return (std::filesystem::temp_directory_path() / std::format("f4mp-{}-{:08x}.session", a_name, std::random_device{}())).string();
	}

	// The container changes in a_packets' WorldStates, in order.
	std::vector<Protocol::IndexedContainerChange> CaughtUp(const LootTest::Packets& a_packets)
	{
		std::vector<Protocol::IndexedContainerChange> out;
		for (const auto& packet : a_packets) {
			if (IsType(packet, MT::kWorldState)) {
				if (const auto msg = Protocol::DecodeWorldState(packet)) {
					out.insert(out.end(), msg->containerChanges.begin(), msg->containerChanges.end());
				}
			}
		}
		return out;
	}

	// a_packets' container changes as the server relays them live (kContainerChanged), at a_index first.
	auto FindLive(LootTest::Packets& a_packets, std::uint32_t a_index)
	{
		return std::ranges::find_if(a_packets, [&](const std::vector<std::uint8_t>& a_packet) {
			const auto msg = IsType(a_packet, MT::kContainerChanged) ? Protocol::DecodeIndexedContainerChange(a_packet) : std::nullopt;
			return msg && msg->index == a_index;
		});
	}
}

TEST("loot sync: two players looting one chest in turns, with a change lost on the way and another arriving twice, end with the same chest and no copies")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	for (auto* game : { &alice, &bob }) {
		game->holders[CHEST] = { { STIMPAK, 5 }, { AMMO, 100 } };
	}

	// Interleaved: each takes or puts in their own game, which reports it; the server numbers them.
	alice.Take(f, CHEST, STIMPAK, 2);  // #0
	bob.Take(f, CHEST, AMMO, 30);      // #1
	alice.Receive(f);
	auto toBob = bob.Fetch(f);
	alice.Put(f, CHEST, STIMPAK, 1);   // #2
	alice.Take(f, CHEST, AMMO, 20);    // #3
	bob.Take(f, CHEST, STIMPAK, 1);    // #4
	alice.Receive(f);
	auto more = bob.Fetch(f);

	// Bob's copy of #2 is lost, and #3 comes twice.
	const auto lost = FindLive(more, 2);
	REQUIRE(lost != more.end());
	more.erase(lost);
	const auto twice = FindLive(more, 3);
	REQUIRE(twice != more.end());
	more.push_back(*twice);
	std::ranges::move(more, std::back_inserter(toBob));
	bob.Handle(f, toBob);

	// #3 and #4 wait for #2; nothing of Alice's after the gap is in Bob's chest yet.
	CHECK(bob.loot.Numbers().Numbers().Next() == 2);
	CHECK(bob.loot.Numbers().Numbers().Waiting() == 2);
	CHECK(bob.In(CHEST, AMMO) == 70);

	// Bob's game asks again after a quiet 15 s; the server sends from #2.
	CHECK(!bob.Wait(f, 14s));
	CHECK(bob.Wait(f, 1s));
	bob.Receive(f);

	CHECK(bob.loot.Numbers().Numbers().Next() == 5);
	CHECK(bob.loot.Numbers().Numbers().Waiting() == 0);
	CHECK(alice.loot.Numbers().Numbers().Next() == 5);
	CHECK(alice.holders[CHEST] == bob.holders[CHEST]);
	CHECK(alice.In(CHEST, STIMPAK) == 3);
	CHECK(alice.In(CHEST, AMMO) == 50);
	// Nothing made or lost: what the chest holds and the two carry adds up to what it held.
	CHECK(alice.In(CHEST, STIMPAK) + alice.Carried(STIMPAK) + bob.Carried(STIMPAK) == 5);
	CHECK(alice.In(CHEST, AMMO) + alice.Carried(AMMO) + bob.Carried(AMMO) == 100);
	CHECK(alice.loot.Numbers().OwnSkipped() + bob.loot.Numbers().OwnSkipped() == 0);
}

TEST("loot sync: a friend's loot during our reload goes into our world after what they took before it, so the chest isn't full again")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	for (auto* game : { &alice, &bob }) {
		game->holders[CHEST] = { { STIMPAK, 10 } };
		game->holders[SAFE] = { { CAPS, 300 } };
	}
	alice.Take(f, CHEST, STIMPAK, 1);  // #0
	bob.Receive(f);
	const auto save = bob.SaveGame(f);  // Bob saves: #0 is in it
	CHECK(save.point.containerFrom == 1);

	alice.Take(f, CHEST, STIMPAK, 4);  // #1..#3, while Bob plays on
	alice.Take(f, CHEST, STIMPAK, 2);
	alice.Take(f, SAFE, CAPS, 100);
	bob.Receive(f);
	CHECK(bob.In(CHEST, STIMPAK) == 3);

	// Bob dies and reloads. During his loading screen Alice loots again (#4): the server sends it to
	// him before it reads his request, so it waits in his inbox ahead of the catch-up.
	alice.Take(f, SAFE, CAPS, 50);
	LootTest::Sync(f, alice.peer);
	bob.LoadGame(f, save);
	bob.Receive(f);
	alice.Receive(f);

	CHECK(bob.loot.Numbers().Numbers().Next() == 5);
	CHECK(bob.loot.Numbers().Numbers().Waiting() == 0);
	CHECK(bob.In(CHEST, STIMPAK) == 3);
	CHECK(bob.In(SAFE, CAPS) == 150);
	CHECK(bob.holders == alice.holders);
}

TEST("loot sync: after the host's game stops without writing its last changes, a friend's next loot still reaches the others")
{
	const auto path = SessionPath("ledger");
	const auto kept = path + ".15s-ago";
	std::filesystem::remove(path);
	Server::Options options;
	options.sessionFile = path;
	Game host{ 1, 0xA11CE }, joiner{ 2, 0xB0B };
	for (auto* game : { &host, &joiner }) {
		game->holders[CHEST] = { { AMMO, 100 } };
	}
	{
		Fixture f{ options };
		host.Join(f, "Host");
		joiner.Join(f, "Joiner");
		host.Take(f, CHEST, AMMO, 10);  // #0, #1
		host.Take(f, CHEST, AMMO, 10);
		host.Receive(f);
		joiner.Receive(f);
	}  // stopping writes the session file
	std::filesystem::copy_file(path, kept, std::filesystem::copy_options::overwrite_existing);
	{
		Fixture f{ options };
		host.Join(f, "Host");
		joiner.Join(f, "Joiner");
		host.Receive(f);
		joiner.Receive(f);
		host.Take(f, CHEST, AMMO, 5);  // #2..#4
		host.Take(f, CHEST, AMMO, 5);
		host.Take(f, CHEST, AMMO, 5);
		joiner.Receive(f);
		CHECK(joiner.loot.Numbers().Numbers().Next() == 5);
	}
	// The host's game froze and was ended: the file it last wrote has only #0 and #1.
	std::filesystem::copy_file(kept, path, std::filesystem::copy_options::overwrite_existing);
	{
		Fixture f{ options };
		host.Join(f, "Host");
		joiner.Join(f, "Joiner");  // asks from #5; the server has 2
		host.Receive(f);
		joiner.Receive(f);
		CHECK(joiner.loot.Numbers().Numbers().Stats().rewinds == 1);
		CHECK(joiner.loot.Numbers().Numbers().Next() == 2);

		// The next loot by either side reaches the other, though it takes a number the joiner had seen.
		host.Take(f, CHEST, AMMO, 7);    // #2 again
		joiner.Take(f, CHEST, AMMO, 3);  // #3
		host.Receive(f);
		joiner.Receive(f);
		CHECK(joiner.loot.Numbers().Numbers().Next() == 4);
		CHECK(host.loot.Numbers().Numbers().Next() == 4);
		CHECK(joiner.In(CHEST, AMMO) == 55);
		CHECK(host.In(CHEST, AMMO) == 55);
	}
	std::filesystem::remove(path);
	std::filesystem::remove(kept);
}

TEST("loot sync: a change the host's game lost, still waiting for its chest in a friend's game, never lands there once the host is back")
{
	// The joiner's safe isn't loaded when the host takes caps from it. The host's game then freezes before
	// writing that to the session file, and starts again from its save: in the session the caps were never
	// taken, and the number goes to the host's next loot. The joiner's safe must end as the host's.
	const auto path = SessionPath("lost");
	const auto kept = path + ".15s-ago";
	std::filesystem::remove(path);
	Server::Options options;
	options.sessionFile = path;
	Game host{ 1, 0xA11CE }, joiner{ 2, 0xB0B };
	for (auto* game : { &host, &joiner }) {
		game->holders[CHEST] = { { AMMO, 100 } };
		game->holders[SAFE] = { { CAPS, 300 } };
	}
	joiner.away.insert(SAFE);
	Game::Save hostSave;
	{
		Fixture f{ options };
		host.Join(f, "Host");
		joiner.Join(f, "Joiner");
		host.Take(f, CHEST, AMMO, 10);  // #0, #1
		host.Take(f, CHEST, AMMO, 10);
		host.Receive(f);
		joiner.Receive(f);
		hostSave = host.SaveGame(f);
	}
	std::filesystem::copy_file(path, kept, std::filesystem::copy_options::overwrite_existing);
	{
		Fixture f{ options };
		host.Join(f, "Host");
		joiner.Join(f, "Joiner");
		host.Take(f, SAFE, CAPS, 50);  // #2
		joiner.Receive(f);
		CHECK(joiner.loot.Waiting().size() == 1);
		CHECK(joiner.In(SAFE, CAPS) == 300);
	}
	std::filesystem::copy_file(kept, path, std::filesystem::copy_options::overwrite_existing);
	host.Restart(hostSave);
	{
		Fixture f{ options };
		host.Join(f, "Host");
		joiner.Join(f, "Joiner");  // asks from #3; the server has 2
		host.Receive(f);
		joiner.Receive(f);
		CHECK(joiner.loot.Numbers().Numbers().Stats().rewinds == 1);
		CHECK(joiner.loot.Waiting().empty());

		host.Take(f, CHEST, AMMO, 5);  // #2 again: another change
		joiner.away.clear();           // the joiner walks to the safe
		joiner.Receive(f);
		CHECK(joiner.In(SAFE, CAPS) == 300);
		CHECK(host.In(SAFE, CAPS) == 300);
		CHECK(joiner.In(CHEST, AMMO) == 75);
		CHECK(joiner.holders == host.holders);

		// The joiner's save made now carries no trace of the lost change either.
		CHECK(joiner.SaveGame(f).waiting.empty());
	}
	std::filesystem::remove(path);
	std::filesystem::remove(kept);
}

TEST("loot sync: after the host's game stops without writing its last loot, its next loot made before a friend is back still reaches the friend")
{
	// The host takes from the chest (numbered from #0) and its game is ended before the session file has it. Back from
	// its save, the host takes from the safe before the joiner rejoins: the server gives that the numbers the joiner
	// already counted. The joiner stayed in its world, and asks from its count: it must still get the safe's take,
	// however many changes it was ahead and however many the host made first.
	for (const std::uint32_t ahead : { 1u, 2u, 3u }) {
		for (const std::uint32_t fresh : { 1u, 2u, 3u }) {
			const auto path = SessionPath(std::format("restart-{}-{}", ahead, fresh));
			const auto kept = path + ".15s-ago";
			std::filesystem::remove(path);
			Server::Options options;
			options.sessionFile = path;
			Game host{ 1, 0xA11CE }, joiner{ 2, 0xB0B };
			for (auto* game : { &host, &joiner }) {
				game->holders[CHEST] = { { AMMO, 100 } };
				game->holders[SAFE] = { { CAPS, 300 } };
			}
			Game::Save hostSave;
			{
				Fixture f{ options };
				host.Join(f, "Host");
				joiner.Join(f, "Joiner");
				host.Receive(f);
				joiner.Receive(f);
				hostSave = host.SaveGame(f);
			}  // the file: no loot yet
			std::filesystem::copy_file(path, kept, std::filesystem::copy_options::overwrite_existing);
			{
				Fixture f{ options };
				host.Join(f, "Host");
				joiner.Join(f, "Joiner");
				host.Receive(f);
				joiner.Receive(f);
				for (std::uint32_t i = 0; i < ahead; ++i) {
					host.Take(f, CHEST, AMMO, 1);
				}
				joiner.Receive(f);
				CHECK(joiner.loot.Numbers().Numbers().Next() == ahead);
			}
			std::filesystem::copy_file(kept, path, std::filesystem::copy_options::overwrite_existing);  // ended before writing them
			host.Restart(hostSave);
			{
				Fixture f{ options };
				host.Join(f, "Host");
				host.Receive(f);
				for (std::uint32_t i = 0; i < fresh; ++i) {
					host.Take(f, SAFE, CAPS, 10);  // numbered from #0 again
				}
				joiner.Join(f, "Joiner");  // asks from its count, `ahead`
				host.Receive(f);
				joiner.Receive(f);
				CHECK(joiner.In(SAFE, CAPS) == 300 - 10 * static_cast<std::int64_t>(fresh));
				CHECK(joiner.loot.Numbers().Numbers().Next() == fresh);
				CHECK(joiner.loot.Waiting().empty());

				// And the next loot by either side reaches the other.
				joiner.Take(f, SAFE, CAPS, 5);
				host.Take(f, SAFE, CAPS, 5);
				host.Receive(f);
				joiner.Receive(f);
				CHECK(host.In(SAFE, CAPS) == joiner.In(SAFE, CAPS));
				CHECK(host.loot.Numbers().Numbers().Next() == fresh + 2);
				CHECK(joiner.loot.Numbers().Numbers().Next() == fresh + 2);
			}
			std::filesystem::remove(path);
			std::filesystem::remove(kept);
		}
	}
}

TEST("loot sync: a save with no session's record, loaded in a session, catches up once and its next save carries the record")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	for (auto* game : { &alice, &bob }) {
		game->holders[CHEST] = { { STIMPAK, 10 } };
	}
	alice.Take(f, CHEST, STIMPAK, 3);
	alice.Take(f, CHEST, STIMPAK, 3);
	bob.Receive(f);

	// Bob loads a save he made alone: no record.
	Game::Save solo{ { { CHEST, { { STIMPAK, 10 } } } }, {}, {}, {} };
	bob.LoadGame(f, solo);
	bob.Receive(f);
	CHECK(bob.In(CHEST, STIMPAK) == 4);
	const auto resaved = bob.SaveGame(f);
	CHECK(resaved.point.sessionId == bob.sessionId);
	CHECK(resaved.point.containerFrom == 2);

	// Reloading that save asks only for what came after it: Alice's loot isn't taken out a second time,
	// and a later loot of hers is.
	alice.Take(f, CHEST, STIMPAK, 1);
	bob.LoadGame(f, resaved);
	bob.Receive(f);
	CHECK(bob.In(CHEST, STIMPAK) == 3);
	CHECK(bob.loot.Numbers().Numbers().Next() == 3);
}

TEST("loot sync: a friend taking what a reloader put in after their save counts as a duplication risk")
{
	// The loop rc5 closes (replaying our own moves); until then the soak measures it.
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	bob.carried[CAPS] = 100;
	const auto save = bob.SaveGame(f);
	bob.Put(f, SAFE, CAPS, 100);  // #0, after his save
	alice.Receive(f);
	alice.Take(f, SAFE, CAPS, 100);  // #1
	bob.Receive(f);
	CHECK(bob.loot.Numbers().DupRisk() == 0);  // live: the caps really left Bob

	bob.LoadGame(f, save);
	bob.Receive(f);
	CHECK(bob.loot.Numbers().OwnSkipped() == 1);
	CHECK(bob.loot.Numbers().DupRisk() == 1);
	CHECK(alice.loot.Numbers().DupRisk() == 0);
}

TEST("loot sync: caps put in a safe the moment before a quickload reach the friend, and their taking them counts as a duplication risk")
{
	// The deposit is made in the last frame before the load: it goes out ahead of the load's request
	// (FlushLoot), so the server numbers it before answering, and its echo reaches Bob live after the load.
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	bob.Receive(f);  // the answer to his hello
	bob.carried[CAPS] = 100;
	const auto save = bob.SaveGame(f);
	bob.Put(f, SAFE, CAPS, 100, false);
	bob.LoadGame(f, save);

	const auto toBob = bob.Fetch(f);
	const auto reply = CaughtUp(toBob);
	REQUIRE(reply.size() == 1);
	CHECK(reply[0].playerId == bob.localId);  // in the answer: numbered before the request was read
	CHECK(reply[0].change.container == SAFE);
	CHECK(std::ranges::find_if(toBob, [](const auto& a_packet) { return IsType(a_packet, MT::kContainerChanged); }) < std::ranges::find_if(toBob, [](const auto& a_packet) { return IsType(a_packet, MT::kWorldState); }));
	bob.Handle(f, toBob);

	// Bob's loaded world has the caps on him and none in the safe; the deposit isn't replayed, and it is
	// counted as undone.
	CHECK(bob.Carried(CAPS) == 100);
	CHECK(bob.In(SAFE, CAPS) == 0);
	CHECK(bob.loot.Numbers().OwnSkipped() == 1);

	// Alice got the deposit, and takes it: she has the caps, and so does Bob.
	alice.Receive(f);
	CHECK(alice.In(SAFE, CAPS) == 100);
	alice.Take(f, SAFE, CAPS, 100);
	bob.Receive(f);
	CHECK(bob.loot.Numbers().DupRisk() == 1);
	CHECK(bob.In(SAFE, CAPS) == 0);

	// What Bob does in the loaded world is his: a later deposit isn't counted as undone.
	bob.Put(f, SAFE, CAPS, 30);
	bob.Receive(f);
	alice.Receive(f);
	CHECK(bob.loot.Numbers().OwnSkipped() == 1);
	CHECK(alice.In(SAFE, CAPS) == 30);
	CHECK(bob.In(SAFE, CAPS) == 30);
}

TEST("loot sync: reloading a save made after a deposit counts nothing as undone, and a friend's later take still lands")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	bob.carried[CAPS] = 100;
	bob.Put(f, SAFE, CAPS, 100);  // #0
	bob.Receive(f);
	const auto save = bob.SaveGame(f);  // the deposit is in it
	alice.Receive(f);
	alice.Take(f, SAFE, CAPS, 40);  // #1

	bob.LoadGame(f, save);
	bob.Receive(f);
	CHECK(bob.In(SAFE, CAPS) == 60);
	CHECK(bob.loot.Numbers().OwnSkipped() == 0);
	CHECK(bob.loot.Numbers().DupRisk() == 0);
}

TEST("loot sync: a friend's take arriving just as our chest loads waits for the put before it, so the chest doesn't keep what was taken")
{
	// Alice puts stimpaks in a chest Bob's game hasn't loaded; Carol takes them out. Bob walks in, and
	// Carol's take reaches him before his game has tried Alice's put again.
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B }, carol{ 3, 0xCA401 };
	for (auto* game : { &alice, &bob, &carol }) {
		game->Join(f, "P");
		game->Receive(f);
	}
	bob.away.insert(CHEST);
	alice.carried[STIMPAK] = 2;
	alice.Put(f, CHEST, STIMPAK, 2);  // #0
	bob.Receive(f);
	CHECK(bob.loot.Waiting().size() == 1);
	carol.Receive(f);
	carol.Take(f, CHEST, STIMPAK, 2);  // #1
	CHECK(carol.Carried(STIMPAK) == 2);

	bob.away.clear();
	bob.Handle(nullptr, bob.Fetch(f));  // the packets, before the frame that tries again
	CHECK(bob.In(CHEST, STIMPAK) == 0);
	bob.Frame(f);
	CHECK(bob.loot.Waiting().empty());
	CHECK(bob.In(CHEST, STIMPAK) == 0);
	CHECK(bob.holders[CHEST] == carol.holders[CHEST]);
}

TEST("loot sync: a corpse a friend looted before its kill reached us keeps its loot until the kill comes, then loses it")
{
	// The server sends the kill first; here it comes late (a reordering, or the kill lost and resent).
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	for (auto* game : { &alice, &bob }) {
		game->holderFacts[RAIDER] = { .kind = LootScope::Holder::kActor, .alive = true };
		game->holders[RAIDER] = { { AMMO, 20 }, { STIMPAK, 2 } };
	}
	alice.Kill(f, RAIDER);
	alice.Take(f, RAIDER, AMMO, 20);
	alice.Take(f, RAIDER, STIMPAK, 1);
	CHECK(alice.loot.Stats().sent == 2);

	auto       toBob = bob.Fetch(f);
	const auto death = std::ranges::find_if(toBob, [](const auto& a_packet) { return IsType(a_packet, MT::kActorDied); });
	REQUIRE(death != toBob.end());
	const auto kill = *death;
	toBob.erase(death);
	bob.Handle(f, toBob);
	CHECK(bob.In(RAIDER, AMMO) == 20);  // alive here: its pockets wait
	CHECK(bob.loot.Waiting().size() == 2);
	bob.Wait(f, 5s);
	CHECK(bob.In(RAIDER, AMMO) == 20);

	bob.Handle(f, { kill });
	CHECK(bob.loot.Waiting().empty());
	CHECK(bob.In(RAIDER, AMMO) == 0);
	CHECK(bob.In(RAIDER, STIMPAK) == 1);
	CHECK(bob.holders[RAIDER] == alice.holders[RAIDER]);
}

TEST("loot sync: a joiner's report of a living NPC's pockets changes nothing for the others, and after ten minutes stops holding up that NPC's loot")
{
	// Carol's game reports what it shouldn't (a build from before the rule, or a changed one): she
	// pickpockets the settler, and trades with him. The settler lives in Bob's game, and never dies there.
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B }, carol{ 3, 0xCA401 };
	for (auto* game : { &alice, &bob, &carol }) {
		game->Join(f, "P");
		game->holderFacts[SETTLER] = { .kind = LootScope::Holder::kActor, .alive = true };
		game->holders[SETTLER] = { { CAPS, 30 }, { STIMPAK, 3 } };
	}
	// Alice's own pickpocketing isn't reported at all.
	alice.Take(f, SETTLER, CAPS, 10);
	CHECK(alice.loot.Stats().sent == 0);
	CHECK(alice.loot.KeptSent(LootScope::Scope::kNotYetDead) == 1);

	carol.SendRaw(f, SETTLER, CAPS, -30);
	carol.SendRaw(f, SETTLER, STIMPAK, -3);
	carol.SendRaw(f, SETTLER, STIMPAK, 1);
	bob.Receive(f);
	CHECK(bob.loot.Waiting().size() == 3);
	CHECK(bob.In(SETTLER, CAPS) == 30);

	CHECK(!bob.Wait(f, 9min));
	CHECK(bob.loot.Waiting().size() == 3);
	bob.Wait(f, 1min);
	// All three were given up together: none went in.
	CHECK(bob.loot.Waiting().empty());
	CHECK(bob.In(SETTLER, CAPS) == 30);
	CHECK(bob.In(SETTLER, STIMPAK) == 3);
	CHECK(bob.loot.KeptApplied(LootScope::Scope::kNotYetDead) == 3);

	// Later the settler dies in Alice's game, and she loots him: that reaches Bob at once.
	alice.Kill(f, SETTLER);
	alice.Take(f, SETTLER, STIMPAK, 3);
	bob.Receive(f);
	CHECK(bob.In(SETTLER, STIMPAK) == 0);
	CHECK(bob.In(SETTLER, CAPS) == 30);
}

TEST("loot sync: a flood of living-NPC loot from a joiner can't push out a friend's loot for a chest that isn't loaded yet")
{
	// The server relays a joiner's flood of pickpocketing reports for NPCs alive in our game (more than
	// the queue holds); among them, a friend takes from a chest across the map.
	Game bob{ 2, 0xB0B };
	bob.holderFacts[SETTLER] = { .kind = LootScope::Holder::kActor, .alive = true };
	bob.holderFacts[RAIDER] = { .kind = LootScope::Holder::kActor, .alive = true };
	bob.holders[SETTLER] = { { CAPS, 9000 } };
	bob.holders[RAIDER] = { { CAPS, 9000 } };
	bob.holders[CHEST] = { { AMMO, 50 } };
	bob.away.insert(CHEST);
	constexpr std::uint32_t CAROL = 3, ALICE = 1;
	LootTest::Packets flood;
	std::uint32_t     index = 0;
	for (; index < LootSync::Loot::MAX_PENDING + 100; ++index) {
		if (index == 1000) {
			flood.push_back(Protocol::Encode(Protocol::IndexedContainerChange{ index++, ALICE, { CHEST, AMMO, -20 } }));
		}
		flood.push_back(Protocol::Encode(Protocol::IndexedContainerChange{ index, CAROL, { index % 2 ? SETTLER : RAIDER, CAPS, -1 } }));
	}
	flood.push_back(Protocol::Encode(Protocol::IndexedContainerChange{ index, ALICE, { SAFE, CAPS, -5 } }));  // after the queue filled
	bob.away.insert(SAFE);
	bob.holders[SAFE] = { { CAPS, 10 } };
	bob.Handle(nullptr, flood);
	CHECK(bob.loot.Waiting().size() == LootSync::Loot::MAX_PENDING);
	CHECK(bob.loot.Stats().pendingFull > 0);

	// Bob walks to the chest and the safe: Alice's takes go in.
	bob.away.clear();
	bob.loot.Retry(bob, LootTest::APPLY_INTERVAL);
	CHECK(bob.In(CHEST, AMMO) == 30);
	CHECK(bob.In(SAFE, CAPS) == 5);
	CHECK(bob.In(SETTLER, CAPS) == 9000);  // nothing of the flood: the NPCs live
	CHECK(bob.In(RAIDER, CAPS) == 9000);
	CHECK(bob.applied == 2);
}

// ---- the session our world is bound to, as SessionSteps moves it (CharacterSessionTests and SessionLifeTests
// drive it with a real server) ------------------------------------------------------------------------------

namespace
{
	// Whether the containers are there, and what went into them.
	struct Chests
	{
		std::vector<Protocol::ContainerChange> applied;
		bool                                   loaded = true;
		TestServer::ChestWorld                 world{ [this](std::uint32_t) { return loaded; }, [this](const Protocol::ContainerChange& a_change) { applied.push_back(a_change); } };
	};
}

TEST("container ledger: a world state that carries changes never lowers the count, an empty one where our count is past its end does")
{
	Chests         chests;
	LootSync::Loot loot;
	const auto     now = Clock::now();
	loot.LoadRecord(0x5E55, 5, {});
	loot.OnWelcome(0x5E55, 2);
	(void)loot.Hello(now);
	CHECK(loot.CatchUp(3, { { 3, FRIEND, { CHEST, STIMPAK, -1 } }, { 4, FRIEND, { CHEST, STIMPAK, -1 } } }, now, chests.world) == 0);  // the changes say which we lack
	CHECK(loot.Point().containerFrom == 5);
	CHECK(chests.applied.empty());
	(void)loot.Hello(now);
	CHECK(loot.CatchUp(5, {}, now, chests.world) == 0);  // the server's log ends where we are
	(void)loot.Hello(now);
	CHECK(loot.CatchUp(4, {}, now, chests.world) == 1);  // it ends before: the server lost #4
	CHECK(loot.Point().containerFrom == 4);
}

TEST("container ledger: a welcome into another session than the save's record starts that session's count from the first")
{
	Chests         chests;
	LootSync::Loot loot;
	loot.LoadRecord(0xAAAA, 7, { { .index = 6, .change = { CHEST, STIMPAK, -1 } } });
	loot.OnWelcome(0xBBBB, 3);
	CHECK(loot.Point().sessionId == 0xBBBB);
	CHECK(loot.Point().containerFrom == 0);
	CHECK(loot.Waiting().empty());
	loot.Live({ 0, 1, { CHEST, STIMPAK, -1 } }, Clock::now(), chests.world);
	CHECK(chests.applied.size() == 1);
}

TEST("container ledger: our own changes are counted but not applied again, under any of our IDs this session")
{
	Chests         chests;
	LootSync::Loot loot;
	const auto     now = Clock::now();
	loot.OnWelcome(0x5E55, 2);
	loot.OnDisconnected();
	loot.OnWelcome(0x5E55, 4);  // came back while the server still held the old connection
	loot.CatchUp(0, { { 0, 2, { CHEST, STIMPAK, -1 } }, { 1, 4, { CHEST, STIMPAK, -1 } } }, now, chests.world);
	CHECK(loot.Point().containerFrom == 2);
	CHECK(chests.applied.empty());
	CHECK(loot.Numbers().OwnSkipped() == 2);
	CHECK(loot.Ours(2));
	CHECK(loot.Ours(4));
}

TEST("container ledger: a change to a container that isn't loaded waits, and later ones to it wait behind it, in order")
{
	Chests         chests;
	LootSync::Loot loot;
	const auto     now = Clock::now();
	loot.OnWelcome(0x5E55, 2);
	chests.loaded = false;
	loot.Live({ 0, 1, { CHEST, STIMPAK, -1 } }, now, chests.world);
	chests.loaded = true;
	loot.Live({ 1, 1, { CHEST, STIMPAK, 5 } }, now, chests.world);  // the chest is here now, but #0 isn't in yet
	CHECK(loot.Waiting().size() == 2);
	loot.Live({ 2, 1, { SAFE, STIMPAK, 1 } }, now, chests.world);
	REQUIRE(chests.applied.size() == 1);
	CHECK(chests.applied[0].container == SAFE);
	CHECK(loot.Retry(CHEST, chests.world) == 2);
	REQUIRE(chests.applied.size() == 3);
	CHECK(chests.applied[1].count == -1);
	CHECK(chests.applied[2].count == 5);
	CHECK(loot.Waiting().empty());
}

TEST("container ledger: a load with no session joined leaves the save's record as it is, and a disconnect keeps it too")
{
	LootSync::Loot loot;
	loot.LoadRecord(0x5E55, 3, {});
	CHECK(!loot.AfterLoad(Clock::now()));
	CHECK(loot.Point().sessionId == 0x5E55);
	CHECK(loot.Point().containerFrom == 3);

	loot.OnWelcome(0x5E55, 2);
	loot.OnDisconnected();
	loot.LoadRecord(0x5E55, 3, {});
	CHECK(!loot.AfterLoad(Clock::now()));  // not in a session now: nothing to ask for
	CHECK(loot.Point().containerFrom == 3);
}

// ---- numbers nobody will ever send, and gaps nobody fills -----------------------------------------

TEST("container ledger: an answer to our request that ends before what waits lets that go, and only that")
{
	const Clock::time_point t0{};
	Ledger ledger;
	ledger.Restart(148);
	for (const auto index : { 150u, 400u, 900u }) {
		ledger.Offer(Change(index), false, t0);
	}
	// Nobody asked: a WorldState says nothing about what waits.
	CHECK(ledger.OnChunk(148, 0, t0) == 0);
	CHECK(ledger.Waiting() == 3);

	// Asked from #148, answered with #148..#151: the server's log ends at #152. #150 was its own.
	ledger.OnRequest(148, t0);
	CHECK(ledger.OnChunk(148, 4, t0) == 0);
	CHECK(ledger.Waiting() == 1);
	CHECK(ledger.Stats().strays == 2);
	CHECK(Indices(ledger.Offer(Change(148), true, t0)) == std::vector<std::uint32_t>{ 148 });
	CHECK(Indices(ledger.Offer(Change(149), true, t0)) == (std::vector<std::uint32_t>{ 149, 150 }));
	CHECK(ledger.Offer(Change(150), true, t0).empty());  // the reply's copy of the one that waited
	CHECK(Indices(ledger.Offer(Change(151), true, t0)) == std::vector<std::uint32_t>{ 151 });
	CHECK(ledger.Next() == 152);

	// Asked from #152, answered with nothing from #152: what waits past it goes, our count stays.
	ledger.Offer(Change(160), false, t0);
	ledger.OnRequest(152, t0);
	CHECK(ledger.OnChunk(152, 0, t0) == 0);
	CHECK(ledger.Waiting() == 0);
	CHECK(ledger.Stats().strays == 3);
	CHECK(ledger.Next() == 152);
	CHECK(!ledger.Due(t0 + 1h));  // nothing left to ask for

	// A full chunk may have more behind it: nothing is let go.
	ledger.Offer(Change(152 + static_cast<std::uint32_t>(Protocol::WORLD_STATE_CHUNK) + 1), false, t0);
	ledger.OnRequest(152, t0);
	CHECK(ledger.OnChunk(152, Protocol::WORLD_STATE_CHUNK, t0) == 0);
	CHECK(ledger.Waiting() == 1);
}

TEST("container ledger: a gap asked for five times that never fills is skipped at the next ask, and what waited behind it goes in")
{
	const Clock::time_point t0{};
	ContainerLedger::Receiver receiver;
	receiver.OnWelcome(1, 1);
	Applied applied;
	receiver.Live(Change(0), t0, applied.Fn());
	receiver.Live(Change(3), t0, applied.Fn());
	receiver.Live(Change(4), t0, applied.Fn());
	receiver.Live(Change(6), t0, applied.Fn());
	CHECK(applied.indices == std::vector<std::uint32_t>{ 0 });

	// Asked at 15, 45, 105, 165 and 225 s; nothing answers.
	std::uint32_t asks = 0;
	for (auto t = t0; t <= t0 + 284s; t += 1s) {
		asks += receiver.Due(t, applied.Fn()) ? 1 : 0;
	}
	CHECK(asks == Ledger::SKIP_AFTER);
	CHECK(receiver.Numbers().Next() == 1);
	CHECK(applied.indices.size() == 1);

	// The sixth ask is due: #1 and #2 are given up, #3 and #4 go in; #5 is a gap of its own, asked for again.
	CHECK(!receiver.Due(t0 + 285s, applied.Fn()));
	CHECK(applied.indices == (std::vector<std::uint32_t>{ 0, 3, 4 }));
	CHECK(receiver.Numbers().Next() == 5);
	CHECK(receiver.Numbers().Waiting() == 1);
	CHECK(receiver.Numbers().Stats().skips == 1);
	CHECK(receiver.Numbers().Stats().skipped == 2);
	CHECK(receiver.Due(t0 + 345s, applied.Fn()));

	// A change going in starts the count of asks again: #5 comes, then a gap at #7 is asked for five times
	// before anything is skipped.
	receiver.Live(Change(5), t0 + 350s, applied.Fn());
	CHECK(applied.indices == (std::vector<std::uint32_t>{ 0, 3, 4, 5, 6 }));
	receiver.Live(Change(8), t0 + 350s, applied.Fn());
	asks = 0;
	for (auto t = t0 + 350s; t <= t0 + 634s; t += 1s) {
		asks += receiver.Due(t, applied.Fn()) ? 1 : 0;
	}
	CHECK(asks == Ledger::SKIP_AFTER);
	CHECK(receiver.Numbers().Stats().skips == 1);
	CHECK(!receiver.Due(t0 + 635s, applied.Fn()));
	CHECK(receiver.Numbers().Stats().skips == 2);
	CHECK(applied.indices.back() == 8);
	CHECK(receiver.Numbers().Waiting() == 0);
}

TEST("loot sync: changes numbered past the end of the server's log, as the fuzz command makes up, are let go at the first ask, and a friend's loot after them reaches the host whole")
{
	Fixture f;
	Game    host{ 1, 0xA11CE }, joiner{ 2, 0xB0B };
	host.Join(f, "Host");
	joiner.Join(f, "Joiner");
	for (auto* game : { &host, &joiner }) {
		game->holders[CHEST] = { { AMMO, 100 } };
		game->holders[SAFE] = { { CAPS, 50 } };
	}
	joiner.Take(f, CHEST, AMMO, 10);  // #0
	host.Receive(f);
	const auto& numbers = host.loot.Numbers().Numbers();
	REQUIRE(numbers.Next() == 1);

	// Live changes with made-up numbers reach the host's game: the one after the next the server will
	// make, and two far past it. Nothing goes in; they wait for #1.
	for (const auto index : { 2u, 400u, 900u }) {
		host.Handle(f, { Protocol::Encode(Protocol::IndexedContainerChange{ index, joiner.localId, { SAFE, CAPS, -5 } }) });
	}
	CHECK(numbers.Waiting() == 3);
	CHECK(host.In(SAFE, CAPS) == 50);

	// The first ask, 15 s on; the server's answer ends at #1, so they go, and nothing is asked for again.
	CHECK(!host.Wait(f, 14s));
	CHECK(host.Wait(f, 1s));
	host.Receive(f);
	CHECK(numbers.Waiting() == 0);
	CHECK(numbers.Stats().strays == 3);
	CHECK(numbers.Next() == 1);
	CHECK(!host.Wait(f, 10min));
	CHECK(numbers.Stats().asked == 1);

	// The joiner's next loot takes #1 and #2, and both go into the host's world as the joiner made them.
	joiner.Take(f, CHEST, AMMO, 5);  // #1
	joiner.Take(f, SAFE, CAPS, 1);   // #2
	host.Receive(f);
	CHECK(numbers.Next() == 3);
	CHECK(numbers.Stats().duplicates == 0);
	CHECK(host.In(CHEST, AMMO) == 85);
	CHECK(host.In(SAFE, CAPS) == 49);
	CHECK(host.holders == joiner.holders);
	CHECK(host.applied == 3);
}

TEST("loot sync: a joiner that rejoins holding a made-up number catches up on what it missed and lets the made-up one go with that answer")
{
	Fixture f;
	Game    host{ 1, 0xA11CE }, joiner{ 2, 0xB0B };
	host.Join(f, "Host");
	joiner.Join(f, "Joiner");
	for (auto* game : { &host, &joiner }) {
		game->holders[CHEST] = { { AMMO, 100 } };
	}
	host.Take(f, CHEST, AMMO, 10);  // #0
	joiner.Receive(f);
	const auto& numbers = joiner.loot.Numbers().Numbers();
	joiner.Handle(f, { Protocol::Encode(Protocol::IndexedContainerChange{ 50, host.localId, { CHEST, AMMO, -40 } }) });
	REQUIRE(numbers.Waiting() == 1);

	// Its connection drops. Away for ten minutes, it asks nothing and skips nothing; the host loots meanwhile.
	f.fake->Drop(joiner.peer);
	joiner.loot.OnDisconnected();
	CHECK(!joiner.Wait(f, 10min));
	CHECK(numbers.Stats().skips == 0);
	host.Take(f, CHEST, AMMO, 10);  // #1
	host.Take(f, CHEST, AMMO, 10);  // #2

	// It comes back on a new connection: the hello asks from #1, and the answer brings #1 and #2.
	joiner.peer = 3;
	joiner.Join(f, "Joiner");
	joiner.Receive(f);
	CHECK(numbers.Next() == 3);
	CHECK(joiner.In(CHEST, AMMO) == 70);
	CHECK(numbers.Stats().strays == 1);  // that answer ended at #3: #50 went with it
	CHECK(numbers.Waiting() == 0);
	CHECK(!joiner.Wait(f, 5min));

	// The host's next loot goes in as it was made.
	host.Take(f, CHEST, AMMO, 1);  // #3
	joiner.Receive(f);
	CHECK(numbers.Next() == 4);
	CHECK(joiner.In(CHEST, AMMO) == 69);
	CHECK(numbers.Stats().skips == 0);
}

TEST("loot sync: a gap whose answers never arrive is skipped after five asks, and the friend's loot behind it and after it goes in")
{
	// The game's clock runs minutes here in moments of the server's: its budget of world states mustn't
	// hold Bob's live changes back while the five asks seem to come at once.
	Server::Options options;
	options.worldStateRefill = std::chrono::milliseconds{ 0 };
	Fixture f{ options };
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	for (auto* game : { &alice, &bob }) {
		game->holders[CHEST] = { { AMMO, 100 } };
	}
	const auto& numbers = bob.loot.Numbers().Numbers();
	const auto  withoutWorldStates = [](LootTest::Packets a_packets) {
		std::erase_if(a_packets, [](const std::vector<std::uint8_t>& a_packet) { return LootTest::IsType(a_packet, MT::kWorldState); });
		return a_packets;
	};

	// Bob's copy of #1 is lost on the way, and every answer to his asks is lost too.
	alice.Take(f, CHEST, AMMO, 10);  // #0
	alice.Take(f, CHEST, AMMO, 10);  // #1
	alice.Take(f, CHEST, AMMO, 10);  // #2
	auto toBob = bob.Fetch(f);
	const auto lost = FindLive(toBob, 1);
	REQUIRE(lost != toBob.end());
	toBob.erase(lost);
	bob.Handle(f, toBob);
	CHECK(numbers.Next() == 1);
	CHECK(numbers.Waiting() == 1);
	const auto before = bob.requests;
	bob.Wait(f, 284s);
	bob.Handle(f, withoutWorldStates(bob.Fetch(f)));
	CHECK(bob.requests - before == Ledger::SKIP_AFTER);
	CHECK(numbers.Next() == 1);
	CHECK(bob.In(CHEST, AMMO) == 90);

	// At the sixth ask #1 is given up and #2 goes in.
	CHECK(!bob.Wait(f, 1s));
	CHECK(numbers.Next() == 3);
	CHECK(numbers.Stats().skips == 1);
	CHECK(numbers.Stats().skipped == 1);
	CHECK(bob.In(CHEST, AMMO) == 80);

	// Alice's next loot goes straight in.
	alice.Take(f, CHEST, AMMO, 5);  // #3
	bob.Receive(f);
	CHECK(numbers.Next() == 4);
	CHECK(bob.In(CHEST, AMMO) == 75);
	CHECK(alice.In(CHEST, AMMO) == 65);  // the change Bob gave up is the difference
}

TEST("container ledger: a friend's change numbered before our own move of the same item goes in as the session orders it")
{
	using ContainerLedger::FriendBeforeOurs;
	using ContainerLedger::OwnAhead;
	// Both took the last one: ours is numbered second, so it was short; the copy stays empty and ours goes back.
	{
		const std::array<OwnAhead, 1> ahead{ { { -1, 0 } } };
		const auto order = FriendBeforeOurs(0, -1, ahead);
		CHECK(order.copy == 0);
		CHECK(order.backs == std::vector<std::int64_t>{ 1 });
	}
	// Plenty for both: nothing goes back, and the copy loses what the friend took.
	{
		const std::array<OwnAhead, 1> ahead{ { { -1, 0 } } };
		const auto order = FriendBeforeOurs(3, -2, ahead);
		CHECK(order.copy == 1);
		CHECK(order.backs == std::vector<std::int64_t>{ 0 });
	}
	// Two left, the friend took two and we one: ours was short by one.
	{
		const std::array<OwnAhead, 1> ahead{ { { -1, 0 } } };
		const auto order = FriendBeforeOurs(1, -2, ahead);
		CHECK(order.copy == 0);
		CHECK(order.backs == std::vector<std::int64_t>{ 1 });
	}
	// Our put in the same moment stays in the container: the friend's take never takes it.
	{
		const std::array<OwnAhead, 1> ahead{ { { 1, 0 } } };
		const auto order = FriendBeforeOurs(1, -1, ahead);
		CHECK(order.copy == 1);
		CHECK(order.backs == std::vector<std::int64_t>{ 0 });
	}
	// A friend's put numbered before our short take fills it: it comes to our player, not the container.
	{
		const std::array<OwnAhead, 1> ahead{ { { -1, 1 } } };
		const auto order = FriendBeforeOurs(0, 1, ahead);
		CHECK(order.copy == 0);
		CHECK(order.backs == std::vector<std::int64_t>{ 0 });
	}
	// A take and a put of ours in a row: the put fills nothing of the take before it.
	{
		const std::array<OwnAhead, 2> ahead{ { { -1, 0 }, { 1, 0 } } };
		const auto order = FriendBeforeOurs(1, -1, ahead);
		CHECK(order.copy == 1);
		CHECK((order.backs == std::vector<std::int64_t>{ 1, 0 }));
	}
}

TEST("container ledger: our moves not yet back numbered are the ones a friend's change comes before, with what went back of each")
{
	ContainerLedger::Receiver receiver;
	receiver.OnWelcome(1, 3);
	receiver.Reported({ CHEST, STIMPAK, -1 });
	receiver.Reported({ CHEST, AMMO, -5 });
	receiver.Reported({ SAFE, STIMPAK, 2 });
	receiver.Reported({ CHEST, STIMPAK, 1 });
	auto ahead = receiver.Ahead(CHEST, STIMPAK);
	REQUIRE(ahead.size() == 2u);
	CHECK(ahead[0].count == -1);
	CHECK(ahead[1].count == 1);
	const std::array<std::int64_t, 2> backs{ 1, 0 };
	receiver.SetBacks(CHEST, STIMPAK, backs);
	CHECK(receiver.Ahead(CHEST, STIMPAK)[0].back == 1);
	// Its echo: gone from what is ahead.
	Applied applied;
	receiver.Live({ 0, 3, { CHEST, STIMPAK, -1 } }, Clock::now(), applied.Fn());
	ahead = receiver.Ahead(CHEST, STIMPAK);
	REQUIRE(ahead.size() == 1u);
	CHECK(ahead[0].count == 1);
	// A load: what we reported before it isn't in the world we have.
	receiver.Load(1, 1);
	CHECK(receiver.Ahead(CHEST, STIMPAK).empty());
}

TEST("loot sync: two players who take a chest's last stimpak at the same moment don't both keep it: the first numbered has it, the copies agree")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	for (auto* game : { &alice, &bob }) {
		game->holders[CHEST] = { { STIMPAK, 1 } };
	}
	// Each takes it from their own copy before the other's take has come.
	alice.Take(f, CHEST, STIMPAK, 1);
	bob.Take(f, CHEST, STIMPAK, 1);
	alice.Receive(f);
	bob.Receive(f);
	CHECK(alice.Carried(STIMPAK) == 1);
	CHECK(bob.Carried(STIMPAK) == 0);  // numbered second: short, and it went back
	CHECK(alice.In(CHEST, STIMPAK) == 0);
	CHECK(bob.In(CHEST, STIMPAK) == 0);
	CHECK(bob.loot.Stats().tookFirst == 1);
	CHECK(bob.loot.Stats().tookFirstItems == 1);
	CHECK(alice.loot.Stats().tookFirst == 0);
	CHECK(bob.lacked == 0);

	// The copies variant: Alice takes and puts back while Bob takes. Numbered take, put, take: Bob's take gets what she put back.
	for (auto* game : { &alice, &bob }) {
		game->holders[SAFE] = { { STIMPAK, 1 } };
	}
	alice.Take(f, SAFE, STIMPAK, 1);
	alice.Put(f, SAFE, STIMPAK, 1);
	bob.Take(f, SAFE, STIMPAK, 1);
	alice.Receive(f);
	bob.Receive(f);
	CHECK(alice.In(SAFE, STIMPAK) == bob.In(SAFE, STIMPAK));
	CHECK(alice.In(SAFE, STIMPAK) + alice.Carried(STIMPAK) + bob.Carried(STIMPAK) == 2);  // one each from the two boxes, none twice
	CHECK(bob.Carried(STIMPAK) == 1);
	CHECK(alice.Carried(STIMPAK) == 1);
}

TEST("loot sync: a player who lost the race for a chest's last stimpak and put it back before hearing so takes the put back out again: one stimpak, not two")
{
	Fixture f;
	Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
	alice.Join(f, "Alice");
	bob.Join(f, "Bob");
	for (auto* game : { &alice, &bob }) {
		game->holders[CHEST] = { { STIMPAK, 1 } };
	}
	// Both take it; Bob puts his back before Alice's take, numbered first, has come.
	alice.Take(f, CHEST, STIMPAK, 1);
	bob.Take(f, CHEST, STIMPAK, 1);
	bob.Put(f, CHEST, STIMPAK, 1);
	for (int round = 0; round < 3; ++round) {
		alice.Receive(f);
		bob.Receive(f);
	}
	CHECK(alice.Carried(STIMPAK) == 1);
	CHECK(bob.Carried(STIMPAK) == 0);
	CHECK(alice.In(CHEST, STIMPAK) == 0);  // the stimpak Bob put back was the one Alice has: it isn't in the chest too
	CHECK(bob.In(CHEST, STIMPAK) == 0);
	CHECK(bob.loot.Stats().tookFromPut == 1);
	CHECK(bob.loot.Stats().tookFromPutShort == 0);
	CHECK(bob.lacked == 1);  // the take back out of his inventory found it gone: in the chest, where it is taken from instead
	CHECK(alice.loot.Stats().tookFromPut == 0);
}

TEST("loot sync: two or three players taking and putting one item at one chest in any order, their changes arriving late, end with the same chest and nothing had twice")
{
	std::mt19937 rng{ 20261202 };
	int          chains = 0;
	for (int run = 0; run < 300; ++run) {
		Fixture f;
		Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B }, carol{ 3, 0xCA401 };
		std::vector<Game*> games{ &alice, &bob };
		if (run % 3 == 0) {
			games.push_back(&carol);
		}
		const auto start = static_cast<std::int64_t>(rng() % 4);
		std::int64_t total = start;
		for (auto* game : games) {
			game->Join(f, "P");
			game->holders[CHEST] = { { STIMPAK, start } };
			game->carried[STIMPAK] = rng() % 3;
			total += game->carried[STIMPAK];
		}
		std::string story;
		for (int step = 0; step < 10; ++step) {
			auto* game = games[rng() % games.size()];
			const auto who = game == &alice ? 'A' : game == &bob ? 'B' : 'C';
			switch (rng() % 4) {
			case 0:
			case 1:
			{
				const auto n = 1 + static_cast<std::int64_t>(rng() % 2);
				story += std::format(" {}take{}", who, n);
				game->Take(f, CHEST, STIMPAK, n);
				break;
			}
			case 2:
				story += std::format(" {}put", who);
				game->Put(f, CHEST, STIMPAK, 1);
				break;
			default:
				story += std::format(" {}recv", who);
				game->Receive(f);
				break;
			}
		}
		for (int round = 0; round < 3; ++round) {
			for (auto* game : games) {
				game->Receive(f);
			}
		}
		std::int64_t had = alice.In(CHEST, STIMPAK);
		bool same = true;
		bool chained = false;
		for (auto* game : games) {
			same = same && game->In(CHEST, STIMPAK) == alice.In(CHEST, STIMPAK);
			had += game->Carried(STIMPAK);
			chained = chained || game->loot.Stats().tookFromPutShort > 0;
		}
		// A player who put back an item they had only by a race they lost, and a third player who took that item before
		// the take putting it right was numbered: that take comes back short (tookFromPutShort). The copies still agree;
		// only the count can be one high. Rare, and it needs three players racing for one item.
		if (same && chained) {
			++chains;
			CHECK(games.size() == 3u);
			continue;
		}
		if (!same || had != total) {
			std::string stats;
			for (auto* game : games) {
				const auto& st = game->loot.Stats();
				stats += std::format(" [reordered {} tookFirst {}/{}/{}/{} lacked {} emptied {}/{}/{}]", st.reordered, st.tookFirst, st.tookFirstItems, st.tookFromPut, st.tookFromPutShort, game->lacked, st.emptiedSent,
					st.emptiedApplied, st.emptiedStacks);
			}
			Test::Fail(__FILE__, __LINE__, std::format("run {}: start {}{} -> chest {}/{}/{} carried {}/{}/{} (total {} had {}){}", run, start, story, alice.In(CHEST, STIMPAK),
				bob.In(CHEST, STIMPAK), carol.In(CHEST, STIMPAK), alice.Carried(STIMPAK), bob.Carried(STIMPAK), carol.Carried(STIMPAK), total, had, stats));
			break;
		}
	}
	CHECK(chains < 30);  // under one run in ten
}

TEST("loot sync: a friend's take of the last and the emptying behind it in one batch: the emptying reads the chest after the take")
{
	// Our roll had more of it than Bob's. Bob puts three in and takes all eight: his take, then the emptying, in one batch.
	// The emptying gives up what a friend took from it, but for what the session put and nobody took since (TryEmpty). It
	// reads the chest after the take: through the console the take had not landed, the emptying read ten, took them all,
	// and the session's two went with it, though it said they were kept.
	for (const bool now : { true, false }) {
		Fixture f;
		Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };
		alice.Join(f, "Alice");
		bob.Join(f, "Bob");
		alice.holders[CHEST] = { { STIMPAK, 7 } };
		bob.holders[CHEST] = { { STIMPAK, 5 } };
		bob.carried[STIMPAK] = 10;
		alice.queueApply = !now;
		bob.Put(f, CHEST, STIMPAK, 3);
		alice.Receive(f);
		alice.Land();
		REQUIRE(alice.In(CHEST, STIMPAK) == 10);
		bob.Take(f, CHEST, STIMPAK, 8);  // the take and the emptying, one frame
		alice.Receive(f);
		alice.Land();
		CHECK(bob.In(CHEST, STIMPAK) == 0);
		CHECK(alice.loot.Stats().emptiedKept == 2);
		CHECK(alice.In(CHEST, STIMPAK) == (now ? 2 : 0));
	}
}

// ---- a companion told to loot a container ------------------------------------------------------------------------

namespace
{
	constexpr std::uint32_t COMPANION = 0x0001F003;
	constexpr std::uint32_t WANDERER = 0x0001F004;  // an NPC who follows nobody
	constexpr std::uint32_t PISTOL = 0x0001F005;

	// Two players in a session, each with a copy of the same chest; COMPANION follows Alice.
	struct TwoAtAChest
	{
		Fixture f;
		Game    alice{ 1, 0xA11CE }, bob{ 2, 0xB0B };

		explicit TwoAtAChest(std::int64_t a_ammo)
		{
			alice.Join(f, "Alice");
			bob.Join(f, "Bob");
			alice.companions[COMPANION] = alice.localId;
			for (auto* game : { &alice, &bob }) {
				game->items[AMMO] = { .kind = LootScope::Item::kAmmo };
				game->items[PISTOL] = { .kind = LootScope::Item::kWeapon };
				game->holders[CHEST] = { { AMMO, a_ammo } };
			}
		}

		void Settle()
		{
			for (int round = 0; round < 2; ++round) {
				alice.Receive(f);
				bob.Receive(f);
			}
		}
	};
}

TEST("companion loot: what our companion takes from a chest leaves a friend's copy too, and touches neither player's inventory")
{
	TwoAtAChest s{ 30 };
	s.alice.holders[CHEST][PISTOL] = s.bob.holders[CHEST][PISTOL] = 1;
	s.alice.NpcTakes(s.f, COMPANION, CHEST, AMMO, 12);
	s.alice.NpcTakes(s.f, COMPANION, CHEST, PISTOL, 1);  // a weapon: each player's own, as the player's take is
	s.Settle();
	CHECK(s.alice.In(CHEST, AMMO) == 18);
	CHECK(s.bob.In(CHEST, AMMO) == 18);
	CHECK(s.bob.In(CHEST, PISTOL) == 1);
	CHECK(s.alice.In(COMPANION, AMMO) == 12);
	CHECK(s.alice.Carried(AMMO) == 0);
	CHECK(s.bob.Carried(AMMO) == 0);
	CHECK(s.alice.loot.Stats().companionSent == 1);
}

TEST("companion loot: a friend was first at the item: the companion keeps theirs, and nothing comes out of our player's inventory")
{
	TwoAtAChest s{ 10 };
	s.alice.carried[AMMO] = 50;  // what a take of our player's would be put right out of
	s.bob.Take(s.f, CHEST, AMMO, 10);
	s.alice.NpcTakes(s.f, COMPANION, CHEST, AMMO, 10);  // Bob's take hasn't come yet
	s.Settle();
	CHECK(s.alice.loot.Stats().reordered >= 1);
	CHECK(s.alice.Carried(AMMO) == 50);
	CHECK(s.alice.loot.Stats().tookFirst == 0);
	CHECK(s.alice.lacked == 0);
	CHECK(s.alice.In(COMPANION, AMMO) == 10);
	CHECK(s.bob.Carried(AMMO) == 10);
	CHECK(s.alice.In(CHEST, AMMO) == 0);
	CHECK(s.bob.In(CHEST, AMMO) == 0);
}

TEST("companion loot: an NPC who isn't our companion, or a companion another game runs, reports nothing")
{
	TwoAtAChest s{ 30 };
	s.alice.NpcTakes(s.f, WANDERER, CHEST, AMMO, 5);
	s.Settle();
	CHECK(s.bob.In(CHEST, AMMO) == 30);
	// Bob has the same companion, whom Alice's game runs: Bob's is a copy.
	s.bob.companions[COMPANION] = s.alice.localId;
	s.bob.NpcTakes(s.f, COMPANION, CHEST, AMMO, 5);
	s.Settle();
	CHECK(s.alice.In(CHEST, AMMO) == 25);  // only the wanderer's, in this world
	CHECK(s.alice.loot.Stats().sent == 0);
	CHECK(s.bob.loot.Stats().sent == 0);
	// Nobody runs them yet: our own companion's take.
	s.alice.companions[COMPANION] = 0;
	s.alice.NpcTakes(s.f, COMPANION, CHEST, AMMO, 3);
	s.Settle();
	CHECK(s.bob.In(CHEST, AMMO) == 22);
}

TEST("companion loot: our player and the companion take from one stack in one frame: both go out, and only our player's is put right")
{
	for (const bool bobFirst : { false, true }) {
		for (const bool playerFirst : { false, true }) {
			TwoAtAChest s{ 10 };
			if (bobFirst) {
				s.bob.Take(s.f, CHEST, AMMO, 10);
			}
			if (playerFirst) {
				s.alice.Take(s.f, CHEST, AMMO, 4, false);
				s.alice.NpcTakes(s.f, COMPANION, CHEST, AMMO, 6);
			} else {
				s.alice.NpcTakes(s.f, COMPANION, CHEST, AMMO, 6, false);
				s.alice.Take(s.f, CHEST, AMMO, 4);
			}
			s.Settle();
			CHECK(s.alice.In(CHEST, AMMO) == 0);
			CHECK(s.bob.In(CHEST, AMMO) == 0);
			CHECK(s.alice.In(COMPANION, AMMO) == 6);
			CHECK(s.alice.Carried(AMMO) == (bobFirst ? 0 : 4));
			CHECK(s.alice.lacked == 0);
			CHECK(s.alice.loot.Stats().sent >= 2);
		}
	}
}

TEST("companion loot: a companion who takes the last of a chest or a corpse empties a friend's copy, though it had rolled more")
{
	for (const auto holder : { CHEST, RAIDER }) {
		TwoAtAChest s{ 0 };
		s.alice.holders[holder] = { { AMMO, 20 } };
		s.bob.holders[holder] = { { AMMO, 24 } };
		if (holder == RAIDER) {
			for (auto* game : { &s.alice, &s.bob }) {
				game->holderFacts[RAIDER] = { .kind = LootScope::Holder::kActor };
				game->dead.insert(RAIDER);
			}
		}
		s.alice.NpcTakes(s.f, COMPANION, holder, AMMO, 20);
		s.Settle();
		CHECK(s.alice.loot.Stats().emptiedSent == 1);
		CHECK(s.bob.In(holder, AMMO) == 0);
		CHECK(s.alice.In(COMPANION, AMMO) == 20);
	}
}
