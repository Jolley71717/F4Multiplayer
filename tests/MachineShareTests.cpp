// Machines players build (game/MachineShare.h): what their scripts move in the builder's game reaches the friends' copies,
// so nothing used up can be taken again; the animations their scripts play; which pieces and parts are shared.

#include "LootGame.h"
#include "game/MachineShare.h"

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
	CHECK(p.host.loot.Stats().scriptedSent == 1);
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
	CHECK(p.friendGame.loot.Stats().scriptedSent == 0);
	CHECK(p.host.loot.Stats().scriptedSent == 0);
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

TEST("machines: a change the session doesn't number undoes nothing in the machine")
{
	Server::Options options;
	options.maxWorldEntries = 1;
	Pair p{ options };
	p.host.Put(p.f, MACHINE, LEAD, 10);
	p.Settle();
	p.host.MachineScript(p.f, MACHINE, LEAD, -10);
	p.Settle();
	CHECK(p.host.scriptedRefusals == 1);
	CHECK(p.host.In(MACHINE, LEAD) == 0);  // used up all the same
	CHECK(p.host.Carried(LEAD) == 10);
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

TEST("machines: past the burst the sums wait their turn, takes first, and none is lost")
{
	ScriptedMoves moves;
	const auto    n = static_cast<std::uint32_t>(ScriptedMoves::BURST);
	CHECK(moves.Due(T0, NEARBY).empty());
	for (std::uint32_t i = 1; i <= n; ++i) {
		moves.Add(MACHINE, i, 1, T0);
	}
	moves.Add(MACHINE, n + 1, -1, T0);
	const auto first = moves.Due(T0 + ScriptedMoves::PUT_SETTLE, NEARBY);
	CHECK(first.size() == n);
	CHECK((first.front() == Change{ MACHINE, n + 1, -1 }));
	CHECK(moves.Size() == 1);
	CHECK(moves.Due(T0 + ScriptedMoves::PUT_SETTLE + 1s, NEARBY).empty());
	CHECK(moves.Due(T0 + ScriptedMoves::PUT_SETTLE + 3s, NEARBY).size() == 1);
}

TEST("machines: a refused change is told again later with what came since, and given up after so many")
{
	ScriptedMoves moves;
	const Change  used{ MACHINE, LEAD, -5 };
	CHECK(moves.Refused(used, T0));
	moves.Add(MACHINE, LEAD, -2, T0 + 1s);
	CHECK(moves.Due(T0 + 1s, NEARBY).empty());
	CHECK((moves.Due(T0 + ScriptedMoves::RETRY_AFTER, NEARBY) == std::vector<Change>{ { MACHINE, LEAD, -7 } }));
	for (int i = 1; i < ScriptedMoves::MAX_TRIES; ++i) {
		CHECK(moves.Refused(used, T0));
		(void)moves.All();
	}
	CHECK(!moves.Refused(used, T0));
	CHECK(moves.Refused(used, T0));  // (counted from the start again)
	moves.Took(used);
	moves.Clear();
	CHECK(moves.Size() == 0);
}

TEST("machines: a sum past what one change carries goes as several")
{
	ScriptedMoves moves;
	moves.Add(MACHINE, AMMO, std::int64_t{ Protocol::MAX_ITEM_COUNT } + 7, T0);
	CHECK((moves.All() == std::vector<Change>{ { MACHINE, AMMO, Protocol::MAX_ITEM_COUNT }, { MACHINE, AMMO, 7 } }));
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
