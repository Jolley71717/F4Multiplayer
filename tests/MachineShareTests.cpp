// Machines players build (game/MachineShare.h): what their scripts move in the builder's game reaches the friends' copies,
// so nothing used up can be taken again; the animations their scripts play; which pieces and parts are shared.

#include "LootGame.h"
#include "BuiltStock.h"
#include "SessionFile.h"
#include "game/MachineShare.h"

#include <filesystem>
#include <thread>
#include <tuple>

using LootTest::Game;
using namespace TestServer;
using namespace MachineShare;

namespace
{
	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t MACHINE_BASE = 0x03000D38;
	constexpr std::uint32_t MACHINE = 0xFF000900;  // the host's ammunition plant, in the host's game
	constexpr std::uint32_t COPY = 0xFF000B01;     // the friend's copy of it
	constexpr std::uint32_t LEAD = 0x000731A4;
	constexpr std::uint32_t AMMO = 0x0001F276;

	const Clock::time_point T0{ std::chrono::hours{ 1 } };
	constexpr auto          NEARBY = [](std::uint32_t) { return true; };
	constexpr auto          FARAWAY = [](std::uint32_t) { return false; };

	struct Pair
	{
		Fixture       f;
		Game          host{ 1, 0xA11CE }, friendGame{ 2, 0xB0B };
		std::uint32_t hostId = 0;

		explicit Pair(Server::Options a_options = {}) :
			f{ a_options }
		{
			for (auto* game : { &host, &friendGame }) {
				game->holderFacts[MACHINE] = game->holderFacts[COPY] = { .kind = LootScope::Holder::kContainer, .storage = true };
			}
			hostId = host.Join(f, "Host");
			friendGame.Join(f, "Friend");
			host.built[MACHINE] = { 0, MACHINE };
			Protocol::WorkshopItem piece;
			piece.refId = MACHINE;
			piece.base = MACHINE_BASE;
			piece.workshop = BENCH;
			piece.position[0] = 100.0f;
			f.fake->Deliver(1, Protocol::Encode(piece, MT::kReportWorkshopItem));
			friendGame.MakeCopy(COPY, { hostId, MACHINE });
			host.carried[LEAD] = 20;
			friendGame.carried[LEAD] = 20;
		}

		void Settle()
		{
			for (int i = 0; i < 2; ++i) {
				host.Receive(f);
				friendGame.Receive(f);
			}
		}
	};

	struct Copies
	{
		std::uintptr_t           graph = 0;
		bool                     takes = true;
		std::vector<std::string> played;
		std::uintptr_t           Graph(const BuiltUse::Key&) { return graph; }
		bool                     Play(const BuiltUse::Key&, const std::string& a_event)
		{
			if (takes) {
				played.push_back(a_event);
			}
			return takes;
		}
	};
}

// ---- the duplication ------------------------------------------------------------------------------------------------

TEST("machines: materials a machine used are gone from the friend's copy, so they can't be taken and used again")
{
	Pair p;
	p.host.Put(p.f, MACHINE, LEAD, 10);
	p.Settle();
	REQUIRE(p.friendGame.In(COPY, LEAD) == 10);

	p.host.MachineScript(p.f, MACHINE, LEAD, -10);  // the machine's script uses them up
	p.Settle();
	CHECK(p.friendGame.In(COPY, LEAD) == 0);
	p.friendGame.Take(p.f, COPY, LEAD, 10);
	p.Settle();
	CHECK(p.friendGame.Carried(LEAD) == 20);
	CHECK(p.host.loot.Stats().machineSent == 1);
}

TEST("machines: a friend feeds the machine, and what it makes and puts in a container is theirs to take, once")
{
	Pair p;
	p.friendGame.Put(p.f, COPY, LEAD, 6);
	p.Settle();
	CHECK(p.host.In(MACHINE, LEAD) == 6);
	p.host.MachineScript(p.f, MACHINE, LEAD, -6);
	p.host.MachineScript(p.f, MACHINE, AMMO, 12);
	p.Settle();
	CHECK(p.friendGame.In(COPY, LEAD) == 0);
	CHECK(p.friendGame.In(COPY, AMMO) == 12);

	p.friendGame.Take(p.f, COPY, AMMO, 12);
	p.Settle();
	CHECK(p.friendGame.Carried(AMMO) == 12);
	CHECK(p.host.In(MACHINE, AMMO) == 0);
}

TEST("machines: a copy's own scripts report nothing, and neither does a reference nobody built")
{
	Pair p;
	p.friendGame.MachineScript(p.f, COPY, AMMO, 5);
	p.host.MachineScript(p.f, 0xFF00AAAA, AMMO, 5);
	p.Settle();
	CHECK(p.friendGame.loot.Stats().machineSent == 0);
	CHECK(p.host.loot.Stats().machineSent == 0);
	CHECK(p.host.In(MACHINE, AMMO) == 0);
}

TEST("machines: a put says no more than the piece still holds")
{
	Pair p;
	p.host.holders[MACHINE][AMMO] = 4;  // the machine put 10 in, and 6 were taken since
	p.host.MachineTold(p.f, MACHINE, AMMO, 10);
	p.Settle();
	CHECK(p.friendGame.In(COPY, AMMO) == 4);
}

TEST("machines: with the session's table full, or the builder's share, a friend's copy still follows the machine")
{
	for (const bool table : { true, false }) {
		Server::Options options;
		(table ? options.maxWorldEntries : options.maxContainerChangesPerPlayer) = 1;
		Pair p{ options };
		p.host.Put(p.f, MACHINE, LEAD, 10);  // the one
		p.Settle();
		REQUIRE(p.friendGame.In(COPY, LEAD) == 10);
		p.host.MachineScript(p.f, MACHINE, LEAD, -7);
		p.host.MachineScript(p.f, MACHINE, AMMO, 5);
		p.Settle();
		CHECK(p.host.In(MACHINE, LEAD) == 3);
		CHECK(p.friendGame.In(COPY, LEAD) == 3);
		CHECK(p.friendGame.In(COPY, AMMO) == 5);
		p.host.Take(p.f, MACHINE, LEAD, 3);  // the builder's own move, past it too
		p.Settle();
		CHECK(p.host.Carried(LEAD) == 13);
		CHECK(p.friendGame.In(COPY, LEAD) == 0);
	}
}

TEST("machines: a friend's take on its way as the machine uses the same things is refused, and their copy shows what is there")
{
	Pair p;
	p.host.Put(p.f, MACHINE, LEAD, 10);
	p.Settle();
	p.host.MachineScript(p.f, MACHINE, LEAD, -8);
	Sync(p.f, 1);
	p.friendGame.Take(p.f, COPY, LEAD, 10);  // (their game hasn't read what the machine used yet)
	CHECK(p.friendGame.Carried(LEAD) == 30);
	p.Settle();
	p.Settle();
	CHECK(p.friendGame.builtRefusals == 1);
	CHECK(p.friendGame.Carried(LEAD) == 20);
	CHECK(p.friendGame.In(COPY, LEAD) == 2);
	CHECK(p.host.In(MACHINE, LEAD) == 2);
}

TEST("machines: a friend's take the session had first stands, and the machine's own take clamps")
{
	Pair p;
	p.host.Put(p.f, MACHINE, LEAD, 10);
	p.Settle();
	p.friendGame.Take(p.f, COPY, LEAD, 4);
	p.host.MachineScript(p.f, MACHINE, LEAD, -10);  // used before the friend's take reached it
	p.Settle();
	CHECK(p.friendGame.In(COPY, LEAD) == 0);
	CHECK(p.host.In(MACHINE, LEAD) == 0);
	p.host.Put(p.f, MACHINE, LEAD, 3);
	p.Settle();
	CHECK(p.friendGame.In(COPY, LEAD) == 3);
}

// ---- when a sum goes ------------------------------------------------------------------------------------------------

TEST("machines: near a friend a take goes at once, a put waits, and what only passes through goes nowhere")
{
	ScriptedMoves moves;
	moves.Add(MACHINE, LEAD, -5, T0);
	CHECK((moves.Due(T0, NEARBY) == std::vector<Change>{ { MACHINE, LEAD, -5 } }));
	CHECK(moves.Size() == 0);

	moves.Add(MACHINE, AMMO, 10, T0);
	CHECK(moves.Due(T0 + 1s, NEARBY).empty());
	moves.Add(MACHINE, AMMO, -10, T0 + 1s);
	CHECK(moves.Size() == 0);

	moves.Add(MACHINE, AMMO, 10, T0);
	CHECK((moves.Due(T0 + ScriptedMoves::PUT_SETTLE, NEARBY) == std::vector<Change>{ { MACHINE, AMMO, 10 } }));
}

TEST("machines: far from every friend the sums wait, and go as one comes near, or before our player's move or a save")
{
	ScriptedMoves moves;
	for (int i = 0; i < 6; ++i) {
		moves.Add(MACHINE, LEAD, -2, T0 + i * 10s);
	}
	CHECK(moves.Due(T0 + 60s, FARAWAY).empty());
	CHECK((moves.Due(T0 + 60s, NEARBY) == std::vector<Change>{ { MACHINE, LEAD, -12 } }));

	moves.Add(MACHINE, LEAD, -2, T0);
	CHECK(moves.Due(T0 + ScriptedMoves::FAR_SETTLE, FARAWAY).size() == 1);

	moves.Add(MACHINE, LEAD, -2, T0);
	moves.Add(MACHINE, AMMO, 3, T0);
	moves.Add(COPY, AMMO, 1, T0);
	CHECK(moves.At(MACHINE).size() == 2);
	CHECK((moves.All() == std::vector<Change>{ { COPY, AMMO, 1 } }));
	CHECK(moves.All().empty());
}

TEST("machines: a sum past what one change carries goes as several")
{
	ScriptedMoves moves;
	moves.Add(MACHINE, AMMO, std::int64_t{ Protocol::MAX_ITEM_COUNT } + 7, T0);
	CHECK((moves.All() == std::vector<Change>{ { MACHINE, AMMO, Protocol::MAX_ITEM_COUNT }, { MACHINE, AMMO, 7 } }));
}

namespace
{
	// a_machines builders beside a friend for an hour, each using two ingredients and dropping its rounds in a storage of its
	// own every 10 s (all at the same moment, as those switched on together are), looked at as WorldSync does (every 100 ms).
	struct Hour
	{
		std::size_t                             takes = 0, puts = 0;           // changes sent
		std::int64_t                            putIn = 0, putOut = 0;         // rounds put in the storages, and told of
		std::chrono::duration<double>           oldestTake{}, oldestPut{};     // the longest one waited
	};

	Hour RunHour(std::uint32_t a_machines)
	{
		constexpr std::uint32_t STORAGE = 0x1000;  // each machine's storage: its id and this
		constexpr std::uint32_t SECOND = 0x000731A3;   // any other item than LEAD
		ScriptedMoves                                                                moves;
		Hour                                                                         out;
		std::map<std::pair<std::uint32_t, std::uint32_t>, Clock::time_point> since;  // the oldest not told of, by key
		for (int tick = 0; tick < 36000; ++tick) {
			const auto now = T0 + tick * 100ms;
			if (tick % 100 == 0) {
				for (std::uint32_t i = 0; i < a_machines; ++i) {
					for (const auto item : { LEAD, SECOND }) {
						moves.Add(MACHINE + i, item, -1, now);
						since.try_emplace({ MACHINE + i, item }, now);
					}
					moves.Add(MACHINE + STORAGE + i, AMMO, 10, now);
					since.try_emplace({ MACHINE + STORAGE + i, AMMO }, now);
					out.putIn += 10;
				}
			}
			for (const auto& change : moves.Due(now, NEARBY)) {
				auto& oldest = change.count < 0 ? out.oldestTake : out.oldestPut;
				oldest = (std::max)(oldest, std::chrono::duration<double>(now - since.at({ change.holder, change.item })));
				since.erase({ change.holder, change.item });
				++(change.count < 0 ? out.takes : out.puts);
				out.putOut += change.count > 0 ? change.count : 0;
			}
		}
		for (const auto& [key, at] : since) {  // those never told of count too
			auto& oldest = key.first < MACHINE + STORAGE ? out.oldestTake : out.oldestPut;
			oldest = (std::max)(oldest, std::chrono::duration<double>(T0 + 1h - at));
		}
		return out;
	}
}

TEST("machines: beside a friend nothing waits its turn, however many machines run for an hour")
{
	for (const std::uint32_t machines : { 4u, 10u, 30u }) {
		const auto hour = RunHour(machines);
		CHECK(hour.oldestTake <= 200ms);
		CHECK(hour.takes == std::size_t{ machines } * 2 * 360);  // each use of each ingredient
		CHECK(hour.oldestPut <= ScriptedMoves::PUT_SETTLE);
		CHECK(hour.putOut == hour.putIn);
	}
}

// ---- a factory for days ---------------------------------------------------------------------------------------------

namespace
{
	constexpr std::uint32_t MACHINES = 20;
	constexpr std::uint32_t STORE = 0x100;   // a machine's storage: its ID and this
	constexpr std::uint32_t LOCAL = 0x4000;  // a copy: its piece's ID and this
	constexpr std::uint32_t SECOND = 0x000731A3;  // any other item than LEAD
	constexpr std::uint32_t CHEST = 0x000A1B2C;

	std::vector<std::uint32_t> FactoryPieces()
	{
		std::vector<std::uint32_t> out;
		for (std::uint32_t i = 0; i < MACHINES; ++i) {
			out.push_back(MACHINE + i);
			out.push_back(MACHINE + STORE + i);
		}
		return out;
	}

	void CopyFactory(Game& a_game, std::uint32_t a_builder)
	{
		for (const auto piece : FactoryPieces()) {
			a_game.MakeCopy(piece + LOCAL, { a_builder, piece });
		}
	}

	bool SameFactory(const Game& a_builder, const Game& a_other)
	{
		return std::ranges::all_of(FactoryPieces(), [&](std::uint32_t a_piece) {
			return std::ranges::all_of(std::initializer_list<std::uint32_t>{ LEAD, SECOND, AMMO }, [&](std::uint32_t a_item) { return a_builder.In(a_piece, a_item) == a_other.In(a_piece + LOCAL, a_item); });
		});
	}
}

TEST("machines: twenty machines for forty hours over four evenings fill nothing, nothing is had twice, and a late joiner sees what they hold")
{
	const TempSessionFile file;
	Server::Options       options;  // the shipped limits
	options.sessionFile = file.path.string();
	Game          host{ 1, 0xA11CE }, friendGame{ 2, 0xB0B }, late{ 3, 0xCAFE };
	std::uint32_t hostId = 0;
	for (const auto piece : FactoryPieces()) {
		host.built[piece] = { 0, piece };
		for (auto* game : { &host, &friendGame, &late }) {
			game->holderFacts[piece] = game->holderFacts[piece + LOCAL] = { .kind = LootScope::Holder::kContainer, .storage = true };
		}
	}
	host.carried[LEAD] = host.carried[SECOND] = 1000000;
	std::int64_t  made = 0, taken = 0;
	std::uint32_t byHand = 0;
	for (int evening = 0; evening < 4; ++evening) {
		{
			Fixture f{ options };
			hostId = host.Join(f, "Host");
			friendGame.Join(f, "Friend");
			if (evening == 0) {
				for (const auto piece : FactoryPieces()) {
					Protocol::WorkshopItem item;
					item.refId = piece;
					item.base = MACHINE_BASE;
					item.workshop = BENCH;
					item.position[0] = 100.0f;
					f.fake->Deliver(1, Protocol::Encode(item, MT::kReportWorkshopItem));
				}
				CopyFactory(friendGame, hostId);
			}
			const auto settle = [&] {
				for (int i = 0; i < 2; ++i) {
					host.Receive(f);
					friendGame.Receive(f);
				}
			};
			settle();
			CHECK(SameFactory(host, friendGame));  // as they were when the server ended
			for (std::uint32_t i = 0; i < MACHINES; ++i) {
				host.Put(f, MACHINE + i, LEAD, 3700);
				host.Put(f, MACHINE + i, SECOND, 3600);
				byHand += 2;
			}
			// Ten hours, a batch of each ingredient every 10 s, told an hour at a time (the server here answers a test ten times
			// a second; the server's own count is tested batch by batch below).
			for (int hour = 0; hour < 10; ++hour) {
				std::vector<LootSync::Move> moves;
				for (std::uint32_t i = 0; i < MACHINES; ++i) {
					for (const auto& [holder, item, count] : { std::tuple{ MACHINE + i, LEAD, -360 }, { MACHINE + i, SECOND, -360 }, { MACHINE + STORE + i, AMMO, 3600 } }) {
						host.MachineScript(f, holder, item, count, false);
						moves.push_back({ holder, item, count });
					}
					made += 3600;
				}
				host.TellMachines(moves);
				host.Handle(f, {});  // (its frame sends them)
			}
			settle();
			CHECK(SameFactory(host, friendGame));
			CHECK(friendGame.In(MACHINE + LOCAL, AMMO) == 0);
			CHECK(friendGame.In(MACHINE + LOCAL, LEAD) == 100 * (evening + 1));
			// The friend asks for materials long used (as a copy that still showed them would): refused.
			const auto refusals = friendGame.builtRefusals;
			f.fake->Deliver(2, Protocol::Encode(Protocol::ContainerChange{ MACHINE, LEAD, -(100 * (evening + 1) + 1), hostId }, MT::kReportContainer));
			// And takes all the rounds of one storage, once.
			taken += friendGame.In(MACHINE + STORE + LOCAL, AMMO);
			friendGame.Take(f, MACHINE + STORE + LOCAL, AMMO, 1000000);
			++byHand;
			settle();
			CHECK(friendGame.builtRefusals == refusals + 1);
			CHECK(friendGame.Carried(AMMO) == taken);
			CHECK(host.In(MACHINE + STORE, AMMO) == 0);
			std::int64_t stored = 0;
			for (std::uint32_t i = 0; i < MACHINES; ++i) {
				stored += host.In(MACHINE + STORE + i, AMMO);
			}
			CHECK(stored + taken == made);

			// Every other loot is shared as ever, and joining late shows the factory as it is.
			host.holders[CHEST][AMMO] = friendGame.holders[CHEST][AMMO] = 5 * (evening + 1);
			host.Take(f, CHEST, AMMO, 2);
			++byHand;
			settle();
			CHECK(friendGame.In(CHEST, AMMO) == 5 * (evening + 1) - 2);
			if (evening == 3) {
				late.Join(f, "Late");
				CopyFactory(late, hostId);
				late.Receive(f);
				late.Receive(f);
				CHECK(SameFactory(host, late));
			}
			host.Disconnect(f);
			friendGame.Disconnect(f);
		}  // the server ends, and saves
		const auto saved = SessionFile::Load(file.path);
		REQUIRE(saved);
		CHECK(saved->containerChanges.size() == byHand);  // the players' own moves, none of the machines'
		CHECK(saved->builtContents.size() == 2 * MACHINES);
	}
	CHECK(byHand == 168);
	CHECK(std::filesystem::file_size(file.path) < 32 * 1024);
}

TEST("machines: the builder loads a save from before a machine's put: what their piece no longer holds is nobody's to take")
{
	Pair p;
	p.host.Put(p.f, MACHINE, LEAD, 10);
	p.Settle();
	const auto save = p.host.SaveGame(p.f);
	p.host.MachineScript(p.f, MACHINE, LEAD, -10);
	p.host.MachineScript(p.f, MACHINE, AMMO, 12);
	p.Settle();
	REQUIRE(p.friendGame.In(COPY, AMMO) == 12);
	std::this_thread::sleep_for(1100ms);  // (the fixture's ten answers a second)
	p.host.LoadGame(p.f, save);  // the piece has its lead again, and none of the rounds
	p.Settle();
	CHECK(p.host.In(MACHINE, AMMO) == 0);
	CHECK(p.host.loot.Stats().machineShort == 12);
	CHECK(p.friendGame.In(COPY, AMMO) == 0);
	p.host.MachineScript(p.f, MACHINE, LEAD, -10);  // made again
	p.host.MachineScript(p.f, MACHINE, AMMO, 12);
	p.Settle();
	p.friendGame.Take(p.f, COPY, AMMO, 24);
	p.Settle();
	CHECK(p.friendGame.Carried(AMMO) == 12);
	CHECK(p.host.In(MACHINE, AMMO) == 0);
}

TEST("machines: what a machine used that never reached the server (its builder's connection went) is told once they are back")
{
	Pair p;
	p.host.Put(p.f, MACHINE, LEAD, 10);
	p.host.MachineScript(p.f, MACHINE, LEAD, -1);
	p.Settle();
	p.host.Disconnect(p.f);
	p.host.MachineScript(p.f, MACHINE, LEAD, -5);
	p.host.Join(p.f, "Host");
	p.Settle();
	CHECK(p.friendGame.In(COPY, LEAD) == 4);
	CHECK(p.host.In(MACHINE, LEAD) == 4);
}

TEST("machines: the builder's own moves past their share are counted once, though their link drops and comes back in the same world")
{
	for (const bool take : { true, false }) {
		Server::Options options;
		options.maxContainerChangesPerPlayer = 1;
		Pair p{ options };
		p.host.Put(p.f, MACHINE, LEAD, 10);  // their share
		p.Settle();
		if (take) {
			p.host.Take(p.f, MACHINE, LEAD, 4);  // summed: no answer comes
		} else {
			p.host.Put(p.f, MACHINE, LEAD, 5);
		}
		p.Settle();
		const auto held = take ? 6 : 15;
		REQUIRE(p.friendGame.In(COPY, LEAD) == held);
		p.host.Disconnect(p.f);
		p.host.MachineScript(p.f, MACHINE, LEAD, -3);  // never told
		p.host.Join(p.f, "Host");
		p.Settle();
		p.Settle();
		CHECK(p.host.In(MACHINE, LEAD) == held - 3);
		CHECK(p.friendGame.In(COPY, LEAD) == held - 3);
		CHECK(p.host.loot.Stats().machineShort == 3);
		p.friendGame.Take(p.f, COPY, LEAD, 100);
		p.Settle();
		CHECK(p.friendGame.Carried(LEAD) == 20 + held - 3);
		CHECK(p.host.In(MACHINE, LEAD) == 0);
	}
}

TEST("machines: a move made after a world state was asked for, and read before it is written, is counted once")
{
	Server::Options options;
	options.maxContainerChangesPerPlayer = 1;
	options.worldStateRefill = 1500ms;
	Pair p{ options };
	p.host.Put(p.f, MACHINE, LEAD, 10);
	p.host.MachineScript(p.f, MACHINE, LEAD, -1);
	p.Settle();
	for (int i = 0; i < 40; ++i) {  // past their budget: the last answer is owed
		p.f.fake->Deliver(1, Protocol::Encode(p.host.loot.Point()));
	}
	p.host.Take(p.f, MACHINE, LEAD, 4);
	p.Settle();
	REQUIRE(p.friendGame.In(COPY, LEAD) == 5);
	p.host.holders[MACHINE][LEAD] = 2;  // (three gone that no one told)
	std::this_thread::sleep_for(1800ms);
	p.Settle();
	p.Settle();
	CHECK(p.host.loot.Stats().machineShort == 3);
	CHECK(p.friendGame.In(COPY, LEAD) == 2);
}

TEST("machines: which of the builder's own moves come on top of what the session says their piece holds")
{
	enum class Move
	{
		kKept,      // made while the link was down, sent after the contents came
		kDropped,   // the same, but let go before it was sent
		kOnItsWay,  // sent, and not read as the contents were written
		kRead,      // read by then
		kLost,      // sent on the connection before, which went with it
	};
	for (const auto how : { Move::kKept, Move::kDropped, Move::kOnItsWay, Move::kRead, Move::kLost }) {
		LootSync::Loot loot;
		Game           game{ 1, 0xA11CE };
		game.built[MACHINE] = { 0, MACHINE };
		game.holderFacts[MACHINE] = { .kind = LootScope::Holder::kContainer, .storage = true };
		const auto welcome = [&] {
			(void)loot.Hello(game.now);
			loot.OnWelcome(7, 1);
			(void)loot.CatchUp(0, {}, game.now, game);
		};
		welcome();
		game.holders[MACHINE][LEAD] = 6;  // 4 of 10 taken
		const std::vector<LootSync::Move> moves{ { MACHINE, LEAD, -4 } };
		REQUIRE(loot.Report(moves, game).size() == 1);
		const Protocol::ContainerChange take{ MACHINE, LEAD, -4, 1 };
		const bool sentFirst = how == Move::kOnItsWay || how == Move::kRead || how == Move::kLost;
		if (sentFirst) {
			loot.Sent(take);
			loot.AllSent();
		}
		if (how == Move::kLost) {
			loot.OnDisconnected();
			welcome();
		}
		const bool read = how == Move::kRead;
		loot.Contents({ 1, MACHINE, 0, true, read ? 1u : 0u, { { LEAD, read ? 6 : 10 } } }, game);
		if (!sentFirst) {
			CHECK(loot.Overtold(game, [](std::uint32_t) {}).empty());  // (not known yet)
			if (how == Move::kKept) {
				loot.Sent(take);
			}
			loot.AllSent();
		}
		const auto over = loot.Overtold(game, [](std::uint32_t) {});
		if (how == Move::kDropped || how == Move::kLost) {
			REQUIRE(over.size() == 1);
			CHECK(over[0].count == -4);
		} else {
			CHECK(over.empty());
		}
	}
}

TEST("machines: what a piece holds waits for the changes numbered before it, and a piece scrapped starts empty")
{
	LootSync::Loot loot;
	Game           game{ 2, 0xB0B };
	game.MakeCopy(COPY, { 1, MACHINE });
	game.holderFacts[COPY] = { .kind = LootScope::Holder::kContainer, .storage = true };
	loot.OnWelcome(7, 2);
	(void)loot.Hello(game.now);
	loot.Contents({ 1, MACHINE, 2, false, 0, { { LEAD, 5 } } }, game);
	CHECK(game.In(COPY, LEAD) == 0);
	loot.Live({ 1, 1, { MACHINE, LEAD, 4, 1 } }, game.now, game);
	CHECK(game.In(COPY, LEAD) == 0);
	loot.Live({ 0, 1, { MACHINE, LEAD, 9, 1 } }, game.now, game);
	CHECK(game.In(COPY, LEAD) == 5);
	loot.Live({ 2, 0, { MACHINE, Protocol::CONTAINER_EMPTIED, -1, 1 } }, game.now, game);
	CHECK(game.In(COPY, LEAD) == 0);
}

TEST("machines: the server counts what machines move for as long as they run, in a few bytes, and an emptied piece starts again")
{
	BuiltStock stock;
	for (int batch = 0; batch < 14400; ++batch) {  // forty hours
		for (std::uint32_t i = 0; i < MACHINES; ++i) {
			CHECK(stock.Sum({ MACHINE + i, AMMO, 10, 1 }));
		}
	}
	CHECK(stock.Of({ 1, MACHINE }, AMMO) == 144000);
	CHECK(stock.Summed().size() == MACHINES);
	CHECK(!stock.Sum({ MACHINE, LEAD, -5, 1 }));  // the builder's own, never the session's
	CHECK(stock.Sum({ MACHINE, AMMO, -200000, 1 }) == 0);
	CHECK(stock.Packets({ 1, MACHINE }, 1, 0).size() == 1);
	stock.Numbered({ MACHINE + 1, Protocol::CONTAINER_EMPTIED, -1, 1 });
	CHECK(stock.Summed().size() == MACHINES - 1);

	// More kinds than a packet: the first says it is all, the rest add to it, and they read back the same.
	for (std::uint32_t item = 100; item <= 100 + Protocol::MAX_BUILT_CONTENTS; ++item) {
		stock.Sum({ MACHINE, item, static_cast<std::int32_t>(item), 1 });
	}
	const auto packets = stock.Packets({ 1, MACHINE }, 1, 9);
	REQUIRE(packets.size() == 2);
	CHECK(packets[0].whole);
	CHECK(!packets[1].whole);
	BuiltStock again;
	for (const auto& packet : packets) {
		again.Restore(packet);
	}
	CHECK(again.Packets({ 1, MACHINE }, 1, 9) == packets);
}

// ---- animations -----------------------------------------------------------------------------------------------------

TEST("machines: containers, blocked activators and each player's own ones share their animations; doors, switches, bells and workbenches don't")
{
	using BuiltUse::Form;
	CHECK(SharesAnimation({ .form = Form::kContainer }));
	CHECK(SharesAnimation({ .form = Form::kActivator, .blocked = true }));  // an elevator's car
	CHECK(SharesAnimation({ .form = Form::kActivator, .forPresser = true }));
	CHECK(!SharesAnimation({ .form = Form::kActivator }));  // a bell: pressed again in the builder's game
	CHECK(!SharesAnimation({ .form = Form::kActivator, .isSwitch = true }));
	CHECK(!SharesAnimation({ .form = Form::kDoor }));
	CHECK(!SharesAnimation({ .form = Form::kContainer, .workbench = true }));
	CHECK(!SharesAnimation({ .form = Form::kOther }));
}

TEST("machines: the builder's game sends an animation as it is played, all of them now and then, and forgets a piece gone")
{
	AnimReporter reporter;
	const auto   ours = [](std::uint32_t) { return true; };
	CHECK(reporter.Poll(T0, ours).empty());
	CHECK(!reporter.Played(0x0001F2A4, "Halt"));  // not made at runtime: no built piece
	CHECK(!reporter.Played(MACHINE, ""));
	CHECK(reporter.Played(MACHINE, "Manufacture"));
	CHECK(reporter.Played(MACHINE, "Halt"));  // the last one counts
	CHECK(reporter.Poll(T0 + 100ms, ours).empty());
	CHECK((reporter.Poll(T0 + 1s, ours) == std::vector<Entry>{ { MACHINE, true, "Halt" } }));
	CHECK(reporter.Poll(T0 + 2s, ours).empty());
	reporter.SendAll();
	CHECK((reporter.Poll(T0 + 3s, ours) == std::vector<Entry>{ { MACHINE, false, "Halt" } }));
	reporter.SendAll();
	CHECK(reporter.Poll(T0 + 4s, [](std::uint32_t) { return false; }).empty());
	CHECK(reporter.Size() == 0);
}

TEST("machines: a copy is given the event once its graph is there, again for a fresh one or a new graph, not for a reminder")
{
	AnimMirror mirror;
	Copies     copies;
	mirror.Set(1, { MACHINE, true, "Level02" });
	CHECK(mirror.Refresh(copies, T0) == 0);  // no graph yet
	copies.graph = 0x1000;
	CHECK(mirror.Refresh(copies, T0 + 1s) == 1);
	mirror.Set(1, { MACHINE, false, "Level02" });
	CHECK(mirror.Refresh(copies, T0 + 2s) == 0);
	mirror.Set(1, { MACHINE, true, "Level02" });
	CHECK(mirror.Refresh(copies, T0 + 3s) == 1);
	mirror.Set(1, { MACHINE, false, "Level03" });
	CHECK(mirror.Refresh(copies, T0 + 4s) == 1);
	copies.graph = 0x2000;
	CHECK(mirror.Refresh(copies, T0 + 5s) == 1);
	CHECK((copies.played == std::vector<std::string>{ "Level02", "Level02", "Level03", "Level03" }));
}

TEST("machines: an event a copy's graph won't take is tried a while, then let be")
{
	AnimMirror mirror;
	Copies     copies;
	copies.graph = 0x1000;
	copies.takes = false;
	mirror.Set(1, { MACHINE, true, "Manufacture" });
	for (int i = 0; i < 20; ++i) {
		CHECK(mirror.Refresh(copies, T0 + i * 1s) == 0);
	}
	CHECK(mirror.Refused() == 1);
	copies.takes = true;
	CHECK(mirror.Refresh(copies, T0 + 60s) == 0);
	mirror.Set(1, { MACHINE, true, "Manufacture" });
	CHECK(mirror.Refresh(copies, T0 + 61s) == 1);
}

TEST("machines: a piece scrapped, or its builder gone, leaves nothing to give a copy")
{
	AnimMirror mirror;
	mirror.Set(1, { MACHINE, true, "Manufacture" });
	mirror.Set(1, { MACHINE + 1, true, "Halt" });
	mirror.Set(2, { MACHINE, true, "Level02" });
	mirror.Forget({ 1, MACHINE });
	CHECK(mirror.Size() == 2);
	CHECK(mirror.WantOf({ 1, MACHINE }).empty());
	mirror.ForgetBuilder(1);
	CHECK(mirror.Size() == 1);
	CHECK(mirror.WantOf({ 2, MACHINE }) == "Level02");
}

TEST("machines: a machine built under a scrapped one's ID is told with no animation of that one's")
{
	AnimReporter reporter;
	const auto   ours = [](std::uint32_t) { return true; };
	CHECK(reporter.Played(MACHINE, "Manufacture"));
	CHECK(reporter.Poll(T0 + 1s, ours).size() == 1);
	reporter.Forget(MACHINE);  // scrapped; another machine of ours has the ID now
	reporter.SendAll();
	CHECK(reporter.Poll(T0 + 2s, ours).empty());
	CHECK(reporter.Played(MACHINE, "Halt"));
	CHECK((reporter.Poll(T0 + 3s, ours) == std::vector<Entry>{ { MACHINE, true, "Halt" } }));
}
