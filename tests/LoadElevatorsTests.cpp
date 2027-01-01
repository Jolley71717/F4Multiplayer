// The load elevators a terminal switches on (src/game/LoadElevators.h), driven through the session server. The terminal's
// script runs in the game of the player who uses it. That the elevator works is shared, one way only, and the others'
// buttons are switched on by their own script.

#include "ServerFixture.h"

#include "game/LoadElevators.h"

#include <map>
#include <set>
#include <vector>

using namespace TestServer;

namespace
{
	using RS = Protocol::RefState;
	using Packets = std::vector<std::vector<std::uint8_t>>;
	using Clock = LoadElevators::Clock;
	using LoadElevators::ELEVATORS;
	using LoadElevators::Place;
	using namespace std::chrono_literals;

	constexpr std::size_t GREENETECH = 0, SURVEILLANCE = 1;

	// One game's copy of one elevator: its buttons' script, and what WorldSync does for it.
	struct Game
	{
		const LoadElevators::Elevator& row;
		Place                          place;
		std::array<bool, 2>            off{ true, true };
		std::array<bool, 2>            loaded{ true, true };
		bool                           global = false, enabler = false, canApply = true;
		Clock::time_point              now{ 1h };
		int                            calls = 0, said = 0;

		explicit Game(std::size_t a_row) :
			row(ELEVATORS[a_row]) {}

		// The terminal's script, as it runs for the player who uses it.
		void UseTerminal()
		{
			off = { false, false };
			global = row.global != 0;
			enabler = row.enabler != 0;
		}

		Packets Look(Clock::duration a_step = 500ms)
		{
			now += a_step;
			Place::Look look;
			look.count = LoadElevators::ButtonsOf(row);
			for (std::size_t i = 0; i < look.count; ++i) {
				look.buttons[i] = { loaded[i], off[i] };
			}
			look.canApply = canApply;
			look.enablerOff = row.enabler != 0 && !enabler;
			look.globalUnset = row.global != 0 && !global;
			const auto act = place.See(look, now);
			for (std::size_t i = 0; i < look.count; ++i) {
				if (act.switchOn[i]) {
					off[i] = false;
					++calls;
				}
			}
			enabler = enabler || act.enable;
			global = global || act.setGlobal;
			Packets out;
			if (act.say) {
				++said;
				RS word{ row.buttons[0] };
				word.open = RS::kYes;
				out.push_back(Protocol::Encode(word, MT::kReportRefState));
			}
			return out;
		}

		void Take(const Packets& a_packets)
		{
			auto states = Decoded(a_packets, MT::kRefStateChanged, Protocol::DecodeRefState);
			for (const auto& world : WorldStates(a_packets)) {
				states.insert(states.end(), world.refStates.begin(), world.refStates.end());
			}
			for (const auto& state : states) {
				if (state.refId == row.buttons[0] && state.open == RS::kYes) {
					place.Heard();
				}
			}
		}

		// Ten seconds of looks, none of which should have anything to say.
		void Settle()
		{
			for (int i = 0; i < 20; ++i) {
				CHECK(Look().empty());
			}
		}

		[[nodiscard]] bool Works() const
		{
			for (std::size_t i = 0; i < LoadElevators::ButtonsOf(row); ++i) {
				if (off[i]) {
					return false;
				}
			}
			return (row.global == 0 || global) && (row.enabler == 0 || enabler);
		}
	};

	void Send(Fixture& a_f, PeerId a_peer, const Packets& a_packets)
	{
		for (const auto& packet : a_packets) {
			a_f.fake->Deliver(a_peer, packet);
		}
	}
}

TEST("load elevators: every row names references the session shares, and none twice")
{
	std::set<std::uint32_t> seen;
	for (const auto& row : ELEVATORS) {
		CHECK(LoadElevators::ButtonsOf(row) >= 1);
		CHECK(row.buttons[0] != 0);
		for (const auto id : { row.buttons[0], row.buttons[1], row.global, row.enabler }) {
			if (id != 0) {
				CHECK(seen.insert(id).second);
			}
		}
		CHECK(Protocol::IsShareableRef(row.buttons[0]));
	}
}

TEST("load elevators: one player at the terminal, and the elevator works for three, whoever hosts")
{
	for (std::size_t row = 0; row < ELEVATORS.size(); ++row) {
		for (const auto user : { PeerId{ 1 }, PeerId{ 2 } }) {
			Fixture                f;
			std::map<PeerId, Game> games;
			for (const auto peer : { PeerId{ 1 }, PeerId{ 2 }, PeerId{ 3 } }) {
				JoinAs(f, peer, std::format("Player{}", peer));
				games.emplace(peer, Game{ row });
			}
			Clear(f, { 1, 2, 3 });
			for (auto& [peer, game] : games) {
				game.Settle();  // nobody has been to the terminal: nothing to say, nothing to do
				CHECK(!game.Works());
				CHECK(game.calls == 0);
			}
			games.at(user).UseTerminal();
			Send(f, user, games.at(user).Look());
			for (auto& [peer, game] : games) {
				game.Take(Received(f, peer));
				game.Settle();
				CHECK(game.Works());
				CHECK(game.said == (peer == user ? 1 : 0));
				CHECK(game.calls == (peer == user ? 0 : static_cast<int>(LoadElevators::ButtonsOf(game.row))));
			}
		}
	}
}

TEST("load elevators: one already on is told as a player comes into the session, host or joiner, so a friend without it gets it")
{
	for (const auto owner : { PeerId{ 1 }, PeerId{ 2 } }) {
		Fixture f;
		JoinAs(f, 1, "Alice");
		JoinAs(f, 2, "Bob");
		Clear(f, { 1, 2 });
		Game has{ SURVEILLANCE }, lacks{ SURVEILLANCE };
		has.UseTerminal();  // in an earlier session, before this was shared
		Send(f, owner, has.Look());
		lacks.Take(Received(f, owner == 1 ? 2 : 1));
		lacks.Settle();
		CHECK(lacks.Works());

		// The link is lost and made again: said anew, once.
		has.place.OnWelcome();
		CHECK(has.Look().size() == 1);
		has.Settle();
	}
}

TEST("load elevators: a player who joins later finds it on")
{
	Server::Options options;
	options.worldStateRefill = std::chrono::milliseconds(1);
	Fixture f{ options };
	JoinAs(f, 1, "Alice");
	Clear(f, { 1 });
	Game host{ GREENETECH }, late{ GREENETECH };
	host.UseTerminal();
	Send(f, 1, host.Look());
	JoinAs(f, 2, "Bob");
	late.Take(Received(f, 2));
	late.Settle();
	CHECK(late.Works());
}

TEST("load elevators: a button is switched on only once it is loaded and its own load has run")
{
	Game game{ GREENETECH };
	game.loaded = { false, true };  // on the ground floor: the button upstairs isn't loaded
	game.Look();
	game.place.Heard();
	for (int i = 0; i < 5; ++i) {  // 2.5 s after it loaded
		game.Look();
		CHECK(game.calls == 0);
	}
	game.Look();
	CHECK(game.off[0]);
	CHECK(!game.off[1]);
	// The terminal upstairs still offers the switch, as its global waits for both: a player who leaves now isn't stuck.
	game.Settle();
	CHECK(!game.global);
	game.loaded = { true, false };  // up the elevator
	game.Settle();
	CHECK(!game.off[0]);
	CHECK(game.global);
	CHECK(game.calls == 2);

	// Not while a menu or a loading screen stops the scripts.
	Game paused{ GREENETECH };
	paused.canApply = false;
	paused.place.Heard();
	paused.Settle();
	CHECK(paused.calls == 0);
	paused.canApply = true;
	paused.Settle();
	CHECK(paused.Works());
}

TEST("load elevators: the way in from the street is there before the panel below is loaded")
{
	Game game{ SURVEILLANCE };
	game.loaded = { false, false };
	game.place.Heard();
	game.Settle();
	CHECK(game.enabler);
	CHECK(!game.global);
	CHECK(game.calls == 0);
}

TEST("load elevators: a call that did nothing is made again, not every look")
{
	Place       place;
	Place::Look look;
	look.count = 1;
	look.buttons[0] = { true, true };
	look.canApply = true;
	place.Heard();
	int  calls = 0;
	auto now = Clock::time_point{ 1h };
	for (int i = 0; i < 60; ++i, now += 500ms) {  // 30 s, from its loading
		calls += place.See(look, now).switchOn[0];
	}
	CHECK(calls == 3);
	look.enablerOff = true;  // nor an enabler that stays off
	int enables = 0;
	for (int i = 0; i < 30; ++i, now += 500ms) {  // 15 s
		enables += place.See(look, now).enable;
	}
	CHECK(enables == 2);
	look.buttons[0].off.reset();  // no script to read: nothing is called
	CHECK(!place.See(look, now + 1min).switchOn[0]);
}

TEST("load elevators: switched off at the terminal, it is off for that player alone and stays off")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	Game alice{ GREENETECH }, bob{ GREENETECH };
	alice.UseTerminal();
	Send(f, 1, alice.Look());
	bob.Take(Received(f, 2));
	bob.Settle();
	bob.off = { true, true };
	bob.global = false;
	const int calls = bob.calls;
	bob.Settle();
	CHECK(bob.calls == calls);
	CHECK(bob.off[0]);
	CHECK(!bob.global);
	alice.Take(Received(f, 1));
	alice.Settle();
	CHECK(alice.Works());
}
