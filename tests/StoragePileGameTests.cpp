// The one pile of shared storage (common/StoragePile.h) between the host's game and friends' games, against a real server: a
// friend's own stash goes into the host's container, and their share comes back to it as they leave, as the rule goes off, or as
// the host stops. Each rule of specs/tla/README.md ("Rules the design needs") has a test named after it, here or, where the book
// of shares alone shows it, in StoragePileTests.cpp. Every test counts the items in the session's worlds.

#include "LootGame.h"

#include "SessionFile.h"

#include <deque>
#include <map>
#include <thread>

namespace
{
	using LootTest::Game;
	using StorageView::Notice;
	using Leaving = StorageView::Client::Leaving;
	using namespace TestServer;

	constexpr std::uint64_t HOST_ID = 0x0000'A11C'E000'0001;
	constexpr std::uint64_t FRIEND_ID = 0x0000'B0B0'0000'0002;
	constexpr std::uint64_t OTHER_ID = 0x0000'C0C0'0000'0003;
	constexpr PeerId        HOST_PEER = 1;
	constexpr PeerId        FRIEND_PEER = 2;
	constexpr PeerId        OTHER_PEER = 3;
	constexpr std::uint32_t CHEST = 0x0001'2345;
	constexpr std::uint32_t LOOSE = 0x0001'2346;  // a container nobody keeps
	constexpr std::uint32_t STIMPAK = 0x0002'3736;
	constexpr std::uint32_t WATER = 0x0004'835D;
	constexpr std::uint32_t TAPE = 0x0004'8360;

	Server::Options Options(bool a_shared = true, bool a_pile = true)
	{
		Server::Options options;
		options.hostIdentity = HOST_ID;
		options.rules.sharedStorage = a_shared;
		options.storagePile = a_pile;
		options.worldStateRefill = std::chrono::milliseconds{ 0 };  // every load's world state goes at once
		return options;
	}

	// The server answers at most 10 heartbeats a second from a player (Sync is one): a game that would ask more waits.
	void Pace(PeerId a_peer)
	{
		using Steady = std::chrono::steady_clock;
		constexpr auto WINDOW = std::chrono::milliseconds{ 1100 };
		static std::map<PeerId, std::deque<Steady::time_point>> syncs;
		auto& times = syncs[a_peer];
		while (!times.empty() && Steady::now() - times.front() >= WINDOW) {
			times.pop_front();
		}
		if (times.size() >= 8) {
			std::this_thread::sleep_until(times.front() + WINDOW);
			times.pop_front();
		}
		times.push_back(Steady::now());
	}

	// One packet loop and a frame, a moment after the last (the host's game says how far it is every so often).
	void Receive(Fixture& a_f, Game& a_game)
	{
		Pace(a_game.peer);
		a_game.now += StorageView::Client::TELL_DONE_EVERY;
		a_game.Receive(a_f);
	}

	void SettleAll(Fixture& a_f, std::initializer_list<Game*> a_games, int a_rounds = 4)
	{
		for (int round = 0; round < a_rounds; ++round) {
			for (auto* game : a_games) {
				Receive(a_f, *game);
			}
		}
	}

	// Whether a friend who leaves is told that their share is handed out. The server says it on a tick of its own, which may come after the
	// last round: some more rounds, until it has.
	bool HandedOut(Fixture& a_f, std::initializer_list<Game*> a_games, const Game& a_leaver)
	{
		for (int more = 0; more < 100 && a_leaver.storage.Left() == Leaving::kWaiting; ++more) {
			std::this_thread::sleep_for(std::chrono::milliseconds{ 2 });
			SettleAll(a_f, a_games, 1);
		}
		return a_leaver.storage.Left() == Leaving::kHandedOut;
	}

	// Whether the host may stop: everybody was handed their share. The server says this on a tick of its own too. Asked for a second at most,
	// under the time it gives a friend who never answers, so that running out doesn't pass for an answer.
	bool ServerHandedOut(Fixture& a_f, std::initializer_list<Game*> a_games)
	{
		const auto by = std::chrono::steady_clock::now() + std::chrono::seconds{ 1 };
		while (!a_f.server.HandedOut() && std::chrono::steady_clock::now() < by) {
			std::this_thread::sleep_for(std::chrono::milliseconds{ 2 });
			SettleAll(a_f, a_games, 1);
		}
		return a_f.server.HandedOut();
	}

	// A game's own stash at the chest: in its copy, or set aside while the copy shows the host's.
	std::int64_t Own(const Game& a_game, std::uint32_t a_item)
	{
		if (!a_game.storage.State().Viewing()) {
			return a_game.In(CHEST, a_item);
		}
		const auto& aside = a_game.storage.Aside();
		const auto  it = aside.find(a_item);
		return it != aside.end() ? it->second : 0;
	}

	void Ready(Game& a_game)
	{
		a_game.holderFacts[CHEST] = { .kind = LootScope::Holder::kContainer, .storage = true };
		a_game.pools = true;
		a_game.used.insert(CHEST);
	}

	// The host's menu turns shared storage on or off as the session runs.
	void Turn(Fixture& a_f, bool a_on)
	{
		Protocol::LiveRules rules;
		rules.rules.sharedStorage = a_on;
		a_f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::HostCommand{ .action = Protocol::HostAction::kSetRules, .rules = rules }));
	}

	// The host's game (its chest holds 5 stimpaks) and a friend's, whose own copy of it holds 2 waters; they carry 3 more.
	struct Session
	{
		Fixture f;
		Game    host{ HOST_PEER, HOST_ID };
		Game    guest{ FRIEND_PEER, FRIEND_ID };

		explicit Session(Server::Options a_options = Options(), const std::optional<Game::Save>& a_host = {}, const std::optional<Game::Save>& a_guest = {}) :
			f(std::move(a_options))
		{
			f.fake->SetLocal(HOST_PEER);
			host.host = true;
			Ready(host);
			Ready(guest);
			host.holders[CHEST][STIMPAK] = 5;
			guest.holders[CHEST][WATER] = 2;
			guest.carried[WATER] = 3;
			if (a_host) {
				host.Restart(*a_host);
			}
			if (a_guest) {
				guest.Restart(*a_guest);
			}
			host.Join(f, "Host");
			guest.Join(f, "Guest");
			Settle(3);
		}

		void Settle(int a_rounds = 4) { SettleAll(f, { &host, &guest }, a_rounds); }

		// The friend looks into the chest, and their stash goes in.
		void Share()
		{
			guest.OpenMenu(f, CHEST);
			Settle(2);
			guest.CloseMenu(f);
			Settle(1);
		}

		void Leave()
		{
			guest.menu.reset();
			CHECK(!guest.storage.Leave());
			guest.Frame(f);
		}

		std::int64_t Total(std::uint32_t a_item) const { return host.In(CHEST, a_item) + host.Carried(a_item) + guest.Carried(a_item) + Own(guest, a_item); }
	};
}

TEST("storage pile: a friend's stash goes into the host's chest as they first look into it, and back to their own copy as they leave")
{
	Session s;
	s.guest.OpenMenu(s.f, CHEST);
	s.Settle();
	CHECK(s.host.In(CHEST, WATER) == 2);
	CHECK(s.guest.In(CHEST, WATER) == 2);  // the copy shows the pile
	CHECK(s.guest.In(CHEST, STIMPAK) == 5);
	CHECK(Own(s.guest, WATER) == 0);
	CHECK(s.guest.Carried(WATER) == 3);
	CHECK(s.guest.storage.Stash().OnWayTo(CHEST).empty());
	s.guest.CloseMenu(s.f);
	s.Settle(2);
	CHECK(s.guest.In(CHEST, WATER) == 0);
	CHECK(s.Total(WATER) == 5);

	s.Leave();
	CHECK(s.guest.storage.Left() == Leaving::kWaiting);
	s.Settle();
	CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.guest.In(CHEST, STIMPAK) == 0);  // the host's stay the host's
	CHECK(s.host.In(CHEST, WATER) == 0);
	CHECK(s.host.In(CHEST, STIMPAK) == 5);
	CHECK(s.Total(WATER) == 5);
	CHECK(s.guest.lacked == 0);
}

TEST("storage pile: a share handed back far from the chest waits until it loads there, saved and loaded in between, and is there once")
{
	Session s;
	s.Share();
	s.guest.unloaded.insert(CHEST);  // the friend's player is elsewhere
	s.Leave();
	s.Settle();
	CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
	CHECK(s.host.In(CHEST, WATER) == 0);
	CHECK(s.guest.In(CHEST, WATER) == 0);
	CHECK(s.guest.stashLater.Waiting().size() == 1);
	const auto save = s.guest.SaveGame(s.f);
	s.guest.LoadGame(s.f, save);
	s.Settle(2);
	CHECK(s.guest.In(CHEST, WATER) == 0);
	s.guest.unloaded.clear();
	s.Settle(2);
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.guest.stashLater.Empty());
	s.Settle(2);
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.host.In(CHEST, STIMPAK) == 5);
}

TEST("storage pile: with the server's or the game's part of it off, a friend's stash stays their own")
{
	for (const bool server : { false, true }) {
		Session s{ Options(true, server) };
		s.guest.pools = !server;
		s.Share();
		CHECK(s.host.In(CHEST, WATER) == 0);
		CHECK(s.guest.In(CHEST, WATER) == 2);
		CHECK(s.guest.Carried(WATER) == 3);
	}
}

TEST("storage pile: what a friend took of others' isn't theirs, and what is left of their share comes back")
{
	Session s;
	s.Share();
	s.host.Take(s.f, CHEST, WATER, 1);  // no water of nobody's or the host's: one of the friend's
	s.Settle(2);
	s.Leave();
	s.Settle();
	CHECK(s.guest.In(CHEST, WATER) == 1);
	CHECK(s.host.In(CHEST, WATER) == 0);
	CHECK(s.host.Carried(WATER) == 1);
	CHECK(s.Total(WATER) == 5);
}

TEST("storage pile: what is nobody's lies in the pile for everybody to see and take, and stays there as a friend leaves")
{
	Fixture f{ Options() };
	Game    host{ HOST_PEER, HOST_ID };
	Game    guest{ FRIEND_PEER, FRIEND_ID };
	f.fake->SetLocal(HOST_PEER);
	host.host = true;
	Ready(host);
	Ready(guest);
	host.used.clear();  // the host never opened it: what the game put there is nobody's
	host.holders[CHEST][STIMPAK] = 5;
	guest.holders[CHEST][WATER] = 2;
	host.Join(f, "Host");
	guest.Join(f, "Guest");
	const auto all = { &host, &guest };
	SettleAll(f, all, 3);
	guest.OpenMenu(f, CHEST);
	SettleAll(f, all, 2);
	CHECK(guest.In(CHEST, STIMPAK) == 5);
	guest.Take(f, CHEST, STIMPAK, 2);
	SettleAll(f, all, 2);
	CHECK(guest.In(CHEST, STIMPAK) == 3);
	CHECK(host.In(CHEST, STIMPAK) == 3);
	guest.CloseMenu(f);
	SettleAll(f, all, 1);
	guest.menu.reset();
	CHECK(!guest.storage.Leave());
	guest.Frame(f);
	SettleAll(f, all);
	CHECK(HandedOut(f, { &host, &guest }, guest));
	CHECK(guest.Carried(STIMPAK) == 2);
	CHECK(guest.In(CHEST, STIMPAK) == 0);  // nobody hands them the rest
	CHECK(guest.In(CHEST, WATER) == 2);
	CHECK(host.In(CHEST, STIMPAK) == 3);
	guest.Disconnect(f);
	guest.Join(f, "Guest");
	SettleAll(f, all, 2);
	guest.OpenMenu(f, CHEST);
	SettleAll(f, all, 2);
	CHECK(guest.In(CHEST, STIMPAK) == 3);
	host.Take(f, CHEST, STIMPAK, 3);
	SettleAll(f, all, 2);
	CHECK(host.Carried(STIMPAK) == 3);
	CHECK(guest.In(CHEST, STIMPAK) == 0);
}

TEST("storage pile: rule once: a friend's save from before their stash went in: it goes again there, and the pile stays as it is")
{
	Session    s;
	const auto before = s.guest.SaveGame(s.f);
	s.Share();
	CHECK(s.host.In(CHEST, WATER) == 2);
	s.guest.LoadGame(s.f, before);
	CHECK(s.guest.In(CHEST, WATER) == 2);
	s.Settle();
	CHECK(s.guest.In(CHEST, WATER) == 0);
	CHECK(s.host.In(CHEST, WATER) == 2);
	CHECK(s.Total(WATER) == 5);
	s.Leave();
	s.Settle();
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.host.In(CHEST, WATER) == 0);
}

// What a changed mod list did to the counts in a save (their form IDs named another item or none): each world's lacks the stash that
// went in. The host's puts it in once more, and the friend's, which has it no longer, owes it, so as many come out again. With the
// friend's save alone in that state, what comes out is the stash itself.
TEST("storage pile: a save whose count lost a stash that went in: the host's chest gets it again, and the friend's world owes it")
{
	for (const bool hosts : { true, false }) {
		Session s;
		s.Share();
		REQUIRE(s.host.In(CHEST, WATER) == 2);
		auto host = s.host.SaveGame(s.f);
		auto guest = s.guest.SaveGame(s.f);
		REQUIRE(host.pile.balances.erase({ CHEST, WATER }) == 1);
		REQUIRE(guest.pile.balances.erase({ CHEST, WATER }) == 1);
		if (hosts) {
			s.host.LoadGame(s.f, host);
			s.Settle();
			CHECK(s.host.In(CHEST, WATER) == 4);
		}
		s.guest.LoadGame(s.f, guest);
		s.Settle();
		CHECK(s.guest.In(CHEST, WATER) == 0);
		CHECK(s.host.In(CHEST, WATER) == (hosts ? 2 : 0));
		CHECK(s.f.Logged("come out of the shared pile"));
	}
}

TEST("storage pile: rule once: loaded with the merge on its way, before anybody answered it")
{
	Session    s;
	const auto before = s.guest.SaveGame(s.f);
	s.guest.OpenMenu(s.f, CHEST);
	Receive(s.f, s.guest);  // the contents come, the stash goes out with the frame
	CHECK(Own(s.guest, WATER) == 0);
	s.guest.LoadGame(s.f, before);
	s.Settle();
	CHECK(s.guest.In(CHEST, WATER) == 0);
	CHECK(s.host.In(CHEST, WATER) == 2);
	CHECK(s.Total(WATER) == 5);
}

TEST("storage pile: rule once: a save made with the merge on its way knows of it, whether the session numbered it or not")
{
	for (const bool arrives : { true, false }) {
		Session s;
		s.guest.OpenMenu(s.f, CHEST);
		Pace(FRIEND_PEER);
		s.guest.Handle(nullptr, s.guest.Fetch(s.f));  // no frame yet: the report is still in our game
		REQUIRE(s.guest.storage.Stash().OnWayTo(CHEST).size() == 1);
		if (!arrives) {
			s.guest.outbox.clear();  // the link lost it
		}
		s.guest.connected = arrives;
		const auto save = s.guest.SaveGame(s.f);
		s.guest.connected = true;
		CHECK(save.pile.onWay.size() == 1);
		s.guest.Disconnect(s.f);
		s.host.Receive(s.f);
		s.guest.Restart(save);
		s.guest.Join(s.f, "Guest");
		s.Settle();
		CHECK(s.guest.storage.Stash().OnWayTo(CHEST).empty());
		CHECK(s.host.In(CHEST, WATER) == (arrives ? 2 : 0));
		CHECK(s.guest.In(CHEST, WATER) == (arrives ? 0 : 2));
		CHECK(s.Total(WATER) == 5);
	}
}

TEST("storage pile: rule once: a stash the session never heard of is their own again once a loaded world has caught up")
{
	Session s;
	s.guest.OpenMenu(s.f, CHEST);
	Pace(FRIEND_PEER);
	s.guest.Handle(nullptr, s.guest.Fetch(s.f));
	s.guest.outbox.clear();
	const auto save = s.guest.SaveGame(s.f);
	s.Settle(1);
	REQUIRE(save.pile.onWay.size() == 1);
	s.guest.LoadGame(s.f, save);  // still in the session
	CHECK(s.guest.In(CHEST, WATER) == 0);
	s.Settle();
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.host.In(CHEST, WATER) == 0);
	CHECK(s.guest.storage.Stash().OnWayTo(CHEST).empty());
}

TEST("storage pile: the chest's contents told again as a stash is on its way show it once, whether they have it yet or not")
{
	for (const bool numbered : { false, true }) {
		Session s;
		s.guest.OpenMenu(s.f, CHEST);
		Receive(s.f, s.guest);
		CHECK(s.guest.In(CHEST, WATER) == 2);
		Pace(FRIEND_PEER);
		const auto held = s.guest.Fetch(s.f);  // the answer waits
		const auto next = s.guest.loot.Numbers().Numbers().Next();
		Protocol::StorageListing contents{ CHEST, numbered ? next + 1 : next, { { STIMPAK, 5 } } };
		if (numbered) {
			contents.stacks.push_back({ WATER, 2 });
		}
		s.guest.storage.OnContents(contents);
		CHECK(s.guest.In(CHEST, WATER) == (numbered ? 4 : 2));  // (both, until the answer says they are the same two)
		s.guest.Handle(s.f, held);
		CHECK(s.guest.In(CHEST, WATER) == 2);
		s.guest.CloseMenu(s.f);
		s.Settle(2);
		CHECK(s.Total(WATER) == 5);
	}
}

TEST("storage pile: rule rest: what the loaded world didn't have yet of what went in comes out of the pile, and goes back in with a later save")
{
	Session    s;
	const auto before = s.guest.SaveGame(s.f);
	s.guest.holders[CHEST][WATER] += 1;  // found since that save
	s.Share();
	CHECK(s.host.In(CHEST, WATER) == 3);
	const auto after = s.guest.SaveGame(s.f);
	s.Settle(1);
	s.guest.LoadGame(s.f, before);
	s.Settle();
	CHECK(s.guest.In(CHEST, WATER) == 0);
	CHECK(s.host.In(CHEST, WATER) == 2);  // the third lies where they found it, in this world
	const auto again = s.guest.SaveGame(s.f);  // this world remembers what it lacked
	CHECK((again.pile.balances.at({ CHEST, WATER }) == StorageView::PileStash::Balance{ 3, 1 }));
	s.guest.LoadGame(s.f, again);
	s.Settle();
	CHECK(s.host.In(CHEST, WATER) == 2);
	s.guest.LoadGame(s.f, after);
	s.Settle();
	CHECK(s.host.In(CHEST, WATER) == 3);
	CHECK(s.guest.In(CHEST, WATER) == 0);
}

TEST("storage pile: rule related: a save that comes from the host's puts nothing in; nor does a container neither player used")
{
	{
		Session s;
		s.guest.related = true;
		s.Share();
		CHECK(s.host.In(CHEST, WATER) == 0);
		CHECK(s.guest.In(CHEST, WATER) == 2);
		// What they put in later is their share as anyone's.
		s.guest.OpenMenu(s.f, CHEST);
		s.Settle(2);
		s.guest.Put(s.f, CHEST, WATER, 3);
		s.Settle(2);
		CHECK(s.host.In(CHEST, WATER) == 3);
		s.Leave();
		s.Settle();
		CHECK(s.guest.In(CHEST, WATER) == 5);
		CHECK(s.host.In(CHEST, WATER) == 0);
	}
	for (const bool host : { false, true }) {
		Fixture f{ Options() };
		Game    keeper{ HOST_PEER, HOST_ID };
		Game    guest{ FRIEND_PEER, FRIEND_ID };
		f.fake->SetLocal(HOST_PEER);
		keeper.host = true;
		Ready(keeper);
		Ready(guest);
		guest.used.clear();
		if (!host) {
			keeper.used.clear();
		}
		keeper.holders[CHEST][WATER] = 2;  // the game's own loot, in both
		guest.holders[CHEST][WATER] = 2;
		keeper.Join(f, "Host");
		guest.Join(f, "Guest");
		SettleAll(f, { &keeper, &guest }, 3);
		guest.OpenMenu(f, CHEST);
		SettleAll(f, { &keeper, &guest }, 2);
		CHECK(keeper.In(CHEST, WATER) == (host ? 4 : 2));
		CHECK(Own(guest, WATER) == (host ? 0 : 2));
	}
}

TEST("storage pile: rule giveback: a stash that can't go in now is their own stash again, never their player's")
{
	Session s;
	s.guest.OpenMenu(s.f, CHEST);
	Pace(FRIEND_PEER);
	s.guest.Handle(nullptr, s.guest.Fetch(s.f));
	REQUIRE(s.guest.storage.Stash().OnWayTo(CHEST).size() == 1);
	s.f.fake->Drop(HOST_PEER);  // the host's game goes as the stash is sent
	Pace(FRIEND_PEER);
	Sync(s.f, FRIEND_PEER);
	s.guest.Frame(s.f);
	SettleAll(s.f, { &s.guest }, 2);
	CHECK(s.guest.storage.Stash().OnWayTo(CHEST).empty());
	CHECK(s.guest.storage.Stats().stashBack == 1);
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.guest.Carried(WATER) == 3);
}

TEST("storage pile: rule giveback: past its share of the session's log the pile takes no more, and the friend and the host are told once")
{
	auto options = Options();
	options.maxWorldEntries = 15;  // the pile may use 5: one item, with its way back
	Session s{ options };
	s.guest.holders[CHEST][TAPE] = 4;
	s.guest.OpenMenu(s.f, CHEST);
	s.Settle();
	CHECK(s.host.In(CHEST, WATER) + s.host.In(CHEST, TAPE) == (s.host.In(CHEST, WATER) != 0 ? 2 : 4));
	CHECK(s.Total(WATER) == 5);
	CHECK(s.Total(TAPE) == 4);
	CHECK(s.guest.Carried(TAPE) == 0);
	CHECK(s.guest.Noticed(Notice::kPileFull) == 1);
	CHECK(s.host.Noticed(Notice::kPileFull) == 1);
	s.guest.CloseMenu(s.f);
	s.Share();
	CHECK(s.guest.Noticed(Notice::kPileFull) == 1);
	CHECK(s.host.Noticed(Notice::kPileFull) == 1);
	CHECK(s.guest.storage.Stats().stashIn == 2);
	s.guest.OpenMenu(s.f, CHEST);  // ordinary loot goes on
	s.Settle(2);
	s.guest.Take(s.f, CHEST, STIMPAK, 1);
	s.Settle(2);
	CHECK(s.host.In(CHEST, STIMPAK) == 4);
	s.Leave();
	s.Settle(8);
	CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));  // what is in finds its way back
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.guest.In(CHEST, TAPE) == 4);
}

TEST("storage pile: rule ack: a share waits until the host's game has taken it out, and is what there was")
{
	Session s;
	s.Share();
	s.host.away.insert(CHEST);  // the host's player is elsewhere
	s.Leave();
	s.Settle();
	CHECK(s.guest.storage.Left() == Leaving::kWaiting);
	CHECK(s.guest.In(CHEST, WATER) == 0);
	CHECK(s.host.In(CHEST, WATER) == 2);
	s.host.away.erase(CHEST);
	s.host.holders[CHEST][WATER] = 1;  // and a script of theirs took one meanwhile
	s.host.Wait(s.f, std::chrono::seconds{ 1 });
	s.Settle();
	CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
	CHECK(s.guest.In(CHEST, WATER) == 1);
	CHECK(s.host.In(CHEST, WATER) == 0);
}

TEST("storage pile: rule later: what a loaded world owes and nobody can pay is never taken from another's share, and their own next stash pays it")
{
	Session s;
	Game    other{ OTHER_PEER, OTHER_ID };
	Ready(other);
	other.Join(s.f, "Other");
	const auto all = { &s.host, &s.guest, &other };
	SettleAll(s.f, all, 3);
	const auto before = s.guest.SaveGame(s.f);
	s.guest.holders[CHEST][WATER] += 1;  // found since that save
	s.guest.OpenMenu(s.f, CHEST);
	SettleAll(s.f, all, 2);
	s.guest.CloseMenu(s.f);
	other.OpenMenu(s.f, CHEST);
	SettleAll(s.f, all, 2);
	other.Take(s.f, CHEST, WATER, 3);  // the guest's, all of it
	SettleAll(s.f, all, 2);
	other.CloseMenu(s.f);
	SettleAll(s.f, all, 1);
	other.holders[CHEST][WATER] += 7;
	other.OpenMenu(s.f, CHEST);
	SettleAll(s.f, all, 2);
	other.CloseMenu(s.f);
	SettleAll(s.f, all, 1);
	CHECK(s.host.In(CHEST, WATER) == 7);
	s.guest.LoadGame(s.f, before);
	SettleAll(s.f, all);
	CHECK(s.guest.In(CHEST, WATER) == 0);
	CHECK(s.host.In(CHEST, WATER) == 7);  // the other's, whatever the guest's world owes
	CHECK(s.guest.storage.Stash().Debts().size() == 1);
	s.guest.holders[CHEST][WATER] += 4;
	s.guest.OpenMenu(s.f, CHEST);
	SettleAll(s.f, all, 2);
	s.guest.CloseMenu(s.f);
	SettleAll(s.f, all, 1);
	CHECK(s.host.In(CHEST, WATER) == 10);
	s.Leave();
	SettleAll(s.f, all);
	CHECK(s.guest.In(CHEST, WATER) == 3);
	CHECK(s.host.In(CHEST, WATER) == 7);
}

TEST("storage pile: rule retell: what a world owes is paid once by a share on its way back, not again by the next stash")
{
	Session    s;
	const auto before = s.guest.SaveGame(s.f);
	s.guest.holders[CHEST][WATER] += 1;  // found since that save
	s.Share();
	CHECK(s.host.In(CHEST, WATER) == 3);
	s.Leave();
	SettleAll(s.f, { &s.guest }, 4);  // out of the pile, but the host's game hasn't heard yet
	s.guest.Disconnect(s.f);
	s.guest.Restart(before);
	s.guest.Join(s.f, "Guest");
	SettleAll(s.f, { &s.guest }, 2);
	CHECK(s.guest.storage.Stash().Debts().size() == 1);
	s.Settle();
	CHECK(s.host.In(CHEST, WATER) == 0);
	CHECK(s.guest.In(CHEST, WATER) == 2);  // that world never found the third
	CHECK(s.guest.storage.Stash().Debts().empty());
	s.Share();
	CHECK(s.host.In(CHEST, WATER) == 2);
	CHECK(s.Total(WATER) == 5);
}

TEST("storage pile: rule replay: a share handed out as the link fails, or loaded away, comes with the session's changes")
{
	Session s;
	s.Share();
	const auto before = s.guest.SaveGame(s.f);
	s.Leave();
	SettleAll(s.f, { &s.host }, 4);  // handed out, but the friend's game never hears of it
	CHECK(s.host.In(CHEST, WATER) == 0);
	s.guest.Disconnect(s.f);
	CHECK(s.guest.storage.Left() == Leaving::kCut);
	CHECK(s.guest.In(CHEST, WATER) == 0);
	s.guest.Join(s.f, "Guest");
	s.Settle(2);
	CHECK(s.guest.In(CHEST, WATER) == 2);
	s.guest.LoadGame(s.f, before);
	CHECK(s.guest.In(CHEST, WATER) == 0);
	s.Settle(2);
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.host.In(CHEST, WATER) == 0);
	CHECK(s.Total(WATER) == 5);
}

TEST("storage pile: rule giveonce: the host loads a save from before a share went out: their chest gives it up again, and nobody gets it twice")
{
	Session s;
	s.Share();
	s.host.now += std::chrono::seconds{ 1 };
	const auto before = s.host.SaveGame(s.f);
	CHECK(before.holders.at(CHEST).at(WATER) == 2);
	s.Leave();
	s.Settle();
	CHECK(s.guest.In(CHEST, WATER) == 2);
	s.host.LoadGame(s.f, before);
	s.Settle();
	CHECK(s.host.In(CHEST, WATER) == 0);
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.Total(WATER) == 5);
}

TEST("storage pile: rule hostwaits: after a load the host's own chest stays shut until their game has the session's changes")
{
	Session s;
	s.Share();
	const auto before = s.host.SaveGame(s.f);
	s.Leave();
	s.Settle();
	CHECK(s.host.In(CHEST, WATER) == 0);
	s.host.LoadGame(s.f, before);
	s.host.OpenMenu(s.f, CHEST);
	CHECK(s.host.hideAsked);
	CHECK(s.host.Noticed(Notice::kClosed) == 1);
	s.Settle(2);
	CHECK(!s.host.menu);
	s.host.OpenMenu(s.f, CHEST);
	CHECK(!s.host.hideAsked);
	CHECK(s.host.menu == std::optional{ CHEST });
	CHECK(s.host.In(CHEST, WATER) == 0);
}

TEST("storage pile: rule lastword: a friend goes only once the host's game has done all their takes: what it finds short is theirs to give back")
{
	Session s;
	s.host.away.insert(CHEST);
	s.guest.used.clear();
	s.host.used.clear();
	s.guest.related = true;  // no stash of theirs in it: their takes alone hold them
	s.guest.OpenMenu(s.f, CHEST);
	s.Settle(2);
	s.guest.Take(s.f, CHEST, STIMPAK, 5);
	s.Settle(2);
	s.Leave();
	s.Settle();
	CHECK(s.guest.storage.Left() == Leaving::kWaiting);
	CHECK(s.guest.Carried(STIMPAK) == 5);
	s.host.holders[CHEST][STIMPAK] = 3;  // two went by a script, unheard of
	s.host.away.erase(CHEST);
	s.host.Wait(s.f, std::chrono::seconds{ 1 });
	s.Settle();
	CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
	CHECK(s.guest.Carried(STIMPAK) == 3);
	CHECK(s.host.In(CHEST, STIMPAK) == 0);
}

TEST("storage pile: rule lastword: a take the host's game hasn't said a word about yet holds the friend too")
{
	Session s;
	s.guest.related = true;
	s.guest.OpenMenu(s.f, CHEST);
	s.Settle(2);
	s.host.holders[CHEST][STIMPAK] = 3;
	s.guest.Take(s.f, CHEST, STIMPAK, 5);
	s.Leave();
	SettleAll(s.f, { &s.guest }, 3);  // the host's game stands still
	CHECK(s.guest.storage.Left() == Leaving::kWaiting);
	s.Settle();
	CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
	CHECK(s.guest.Carried(STIMPAK) == 3);
}

TEST("storage pile: rule lastword: past the time limit a friend may go, and the rest comes the next time they join")
{
	auto options = Options();
	options.pileLeaveLimit = std::chrono::milliseconds{ 100 };
	Session s{ options };
	s.Share();
	s.host.away.insert(CHEST);
	s.Leave();
	std::this_thread::sleep_for(std::chrono::milliseconds{ 150 });
	s.Settle(2);
	CHECK(s.guest.storage.Left() == Leaving::kCut);
	CHECK(s.guest.In(CHEST, WATER) == 0);
	s.guest.Disconnect(s.f);
	s.host.away.erase(CHEST);
	s.host.Wait(s.f, std::chrono::seconds{ 1 });
	SettleAll(s.f, { &s.host }, 2);
	CHECK(s.host.In(CHEST, WATER) == 0);
	s.guest.Join(s.f, "Guest");
	s.Settle(2);
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.Total(WATER) == 5);
}

TEST("storage pile: rule lastword: a game whose server never answers may go after its own limit")
{
	Session s;
	s.Share();
	s.Leave();
	s.guest.now += StorageView::Client::LEAVE_WITHIN;
	s.guest.storage.Frame();
	CHECK(s.guest.storage.Left() == Leaving::kCut);
}

TEST("storage pile: rule handout: a host who stops has everybody's share handed out first")
{
	Session s;
	Game    other{ OTHER_PEER, OTHER_ID };
	Ready(other);
	other.holders[CHEST][WATER] = 7;
	other.Join(s.f, "Other");
	SettleAll(s.f, { &s.host, &s.guest, &other }, 3);
	s.Share();
	other.OpenMenu(s.f, CHEST);
	SettleAll(s.f, { &s.host, &s.guest, &other }, 3);
	CHECK(s.host.In(CHEST, WATER) == 9);
	CHECK(!s.f.server.HandedOut());
	s.f.server.HandOut();
	SettleAll(s.f, { &s.host, &s.guest, &other }, 5);
	CHECK(ServerHandedOut(s.f, { &s.host, &s.guest, &other }));
	CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
	CHECK(HandedOut(s.f, { &s.host, &s.guest, &other }, other));
	CHECK(!other.storage.State().Viewing());
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(other.In(CHEST, WATER) == 7);
	CHECK(s.host.In(CHEST, WATER) == 0);
	CHECK(s.host.In(CHEST, STIMPAK) == 5);
}

TEST("storage pile: rule handout: the host stops only once the friend's game has said the goodbye back, so no share is dropped on its way")
{
	Session s;
	s.Share();
	s.f.server.HandOut();
	SettleAll(s.f, { &s.host }, 4);  // the friend's game reads nothing meanwhile
	CHECK(!s.f.server.HandedOut());
	s.Settle();
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
	CHECK(ServerHandedOut(s.f, { &s.host, &s.guest }));
	CHECK(s.host.In(CHEST, WATER) == 0);
}

TEST("storage pile: rule handout: what the host gives back of a friend's after that friend was let go waits in the session for them")
{
	for (const bool load : { false, true }) {
		TempSessionFile file;
		auto            options = Options();
		options.sessionFile = file.path.string();
		std::optional<Game::Save> hostSave;
		std::optional<Game::Save> guestSave;
		{
			Session s{ options };
			s.Share();
			s.host.now += std::chrono::seconds{ 1 };
			const auto before = s.host.SaveGame(s.f);
			s.host.Take(s.f, CHEST, WATER, 2);  // both of the friend's
			s.Settle(2);
			s.f.server.HandOut();
			s.Settle();
			CHECK(ServerHandedOut(s.f, { &s.host, &s.guest }));
			CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
			CHECK(s.guest.In(CHEST, WATER) == 0);
			if (load) {
				s.host.LoadGame(s.f, before);
			} else {
				s.host.Put(s.f, CHEST, WATER, 2);
			}
			s.Settle();
			CHECK(s.host.In(CHEST, WATER) == 2);
			s.host.now += std::chrono::seconds{ 1 };
			hostSave = s.host.SaveGame(s.f);
			guestSave = s.guest.SaveGame(s.f);
		}
		Session s{ options, hostSave, guestSave };
		CHECK(s.host.In(CHEST, WATER) == 2);
		s.Leave();
		s.Settle();
		CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
		CHECK(s.guest.In(CHEST, WATER) == 2);
		CHECK(s.host.In(CHEST, WATER) == 0);
		CHECK(s.Total(WATER) == 5);
	}
}

TEST("storage pile: rule handout: with nobody here to hand anything to, the host stops at once")
{
	Fixture f{ Options() };
	f.server.HandOut();
	for (int i = 0; i < 100 && !f.server.HandedOut(); ++i) {
		std::this_thread::sleep_for(std::chrono::milliseconds{ 10 });
	}
	CHECK(f.server.HandedOut());
}

TEST("storage pile: rule handout: with the rule off an absent friend's share doesn't hold up a host who stops, and stays theirs")
{
	TempSessionFile file;
	auto            options = Options();
	options.sessionFile = file.path.string();
	std::optional<Game::Save> hostSave;
	{
		Session s{ options };
		s.Share();
		hostSave = s.host.SaveGame(s.f);
		s.guest.Disconnect(s.f);
	}
	auto next = Options(false);
	next.sessionFile = file.path.string();
	Fixture f{ next };
	Game    host{ HOST_PEER, HOST_ID };
	f.fake->SetLocal(HOST_PEER);
	host.host = true;
	Ready(host);
	host.Restart(*hostSave);
	host.Join(f, "Host");
	SettleAll(f, { &host }, 3);
	f.server.HandOut();
	SettleAll(f, { &host }, 3);
	CHECK(ServerHandedOut(f, { &host }));
	CHECK(host.In(CHEST, WATER) == 2);
}

TEST("storage pile: a container the host gives back hands every share out first, also when the save they loaded has it as nobody's")
{
	for (const bool loaded : { false, true }) {
		Session    s;
		const auto before = s.host.SaveGame(s.f);
		s.Share();
		CHECK(s.host.In(CHEST, WATER) == 2);
		if (loaded) {
			s.host.lost.insert(CHEST);  // in that save the settlement isn't theirs yet: it is never listed again
			s.host.LoadGame(s.f, before);
			s.Settle();
		}
		s.host.GiveBack(s.f, CHEST);
		s.Settle();
		CHECK(Own(s.guest, WATER) == 2);
		CHECK(s.host.In(CHEST, WATER) == 0);
		CHECK(s.host.In(CHEST, STIMPAK) == 5);
		CHECK(s.Total(WATER) == 5);
		CHECK(s.f.LoggedSoon("given back by the host's game"));  // on a tick of the server's own, maybe after the last round
	}
}

TEST("storage pile: the switch turned off as the session runs hands every share back, and on again each stash goes in once")
{
	Session s;
	s.guest.OpenMenu(s.f, CHEST);
	s.Settle();
	CHECK(s.host.In(CHEST, WATER) == 2);
	Turn(s.f, false);
	s.Settle();
	CHECK(!s.guest.storage.State().Viewing());  // the menu that showed the host's things closed
	CHECK(!s.guest.menu);
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.guest.In(CHEST, STIMPAK) == 0);
	CHECK(s.host.In(CHEST, WATER) == 0);
	CHECK(s.host.In(CHEST, STIMPAK) == 5);

	// Off, the chest is each player's own: what the friend puts in or takes out is no other game's.
	s.guest.OpenMenu(s.f, CHEST);
	s.guest.Put(s.f, CHEST, WATER, 3);
	s.Settle(2);
	CHECK(s.guest.In(CHEST, WATER) == 5);
	CHECK(s.host.In(CHEST, WATER) == 0);

	// On again with that menu open: it shows the host's, and the whole stash goes in, once.
	Turn(s.f, true);
	s.Settle();
	CHECK(s.guest.storage.State().Viewing());
	CHECK(s.host.In(CHEST, WATER) == 5);
	CHECK(s.guest.In(CHEST, STIMPAK) == 5);
	s.guest.CloseMenu(s.f);
	s.Settle(2);
	CHECK(s.Total(WATER) == 5);
	CHECK(s.host.In(CHEST, STIMPAK) == 5);
}

TEST("storage pile: a save from before a put or a take, loaded once the switch is off, gives nothing twice and loses nothing")
{
	for (const bool put : { true, false }) {
		Session s;
		s.Share();
		const auto before = s.guest.SaveGame(s.f);
		s.guest.OpenMenu(s.f, CHEST);
		s.Settle(2);
		if (put) {
			s.guest.Put(s.f, CHEST, WATER, 3);
		} else {
			s.guest.Take(s.f, CHEST, STIMPAK, 4);
		}
		s.Settle(2);
		s.guest.CloseMenu(s.f);
		Turn(s.f, false);
		s.Settle();
		s.guest.LoadGame(s.f, before);
		s.Settle(5);
		CHECK(s.Total(WATER) == 5);
		CHECK(s.Total(STIMPAK) == 5);
		CHECK(s.host.In(CHEST, STIMPAK) == 5);
		CHECK(s.host.In(CHEST, WATER) == 0);
		CHECK(s.guest.Carried(WATER) == 3);
	}
}

TEST("storage pile: rule recall: a save from before a put, loaded after its share came back, gives nothing twice, as they left or not")
{
	for (const bool loadAway : { true, false }) {
		Session s;
		s.Share();
		const auto before = s.guest.SaveGame(s.f);
		s.guest.OpenMenu(s.f, CHEST);
		s.Settle(2);
		s.guest.Put(s.f, CHEST, WATER, 3);
		s.Settle(2);
		s.guest.CloseMenu(s.f);
		const auto after = s.guest.SaveGame(s.f);
		s.Leave();
		s.Settle();
		CHECK(s.guest.In(CHEST, WATER) == 5);
		s.guest.Disconnect(s.f);
		if (loadAway) {
			s.guest.Restart(before);
			s.guest.Join(s.f, "Guest");
		} else {
			s.guest.Join(s.f, "Guest");
			s.Settle(2);
			s.guest.LoadGame(s.f, before);
		}
		s.Settle(5);
		CHECK(s.guest.Carried(WATER) == 3);
		CHECK(s.Total(WATER) == 5);
		s.guest.LoadGame(s.f, after);  // and the put done again
		s.Settle(5);
		CHECK(s.guest.Carried(WATER) == 0);
		CHECK(s.Total(WATER) == 5);
	}
}

TEST("storage pile: a friend who leaves right as the host turns the switch off waits for their share")
{
	Session s;
	s.Share();
	CHECK(s.host.In(CHEST, WATER) == 2);
	Turn(s.f, false);
	s.guest.Receive(s.f);
	CHECK(!s.guest.storage.State().Shared());
	s.Leave();
	s.Settle();
	CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.host.In(CHEST, WATER) == 0);
}

TEST("storage pile: a move on its way as the host turns the switch off is undone in the friend's game, never lost")
{
	for (const bool put : { true, false }) {
		Session s;
		s.Share();
		s.guest.OpenMenu(s.f, CHEST);
		s.Settle(2);
		Turn(s.f, false);  // the friend's game hasn't heard yet
		if (put) {
			s.guest.Put(s.f, CHEST, WATER, 3);
		} else {
			s.guest.Take(s.f, CHEST, STIMPAK, 4);
		}
		s.Settle(5);
		CHECK(s.Total(WATER) == 5);
		CHECK(s.Total(STIMPAK) == 5);
		CHECK(s.host.In(CHEST, STIMPAK) == 5);
		CHECK(s.host.In(CHEST, WATER) == 0);
	}
}

TEST("storage pile: a session hosted without shared storage takes it up as the switch is turned on")
{
	Session s{ Options(false) };
	CHECK(s.host.In(CHEST, WATER) == 0);
	Turn(s.f, true);
	s.Settle();
	s.Share();
	CHECK(s.host.In(CHEST, WATER) == 2);
	Turn(s.f, false);
	s.Settle();
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.host.In(CHEST, WATER) == 0);
	CHECK(s.host.In(CHEST, STIMPAK) == 5);
	CHECK(s.Total(WATER) == 5);
}

TEST("storage pile: what the host put in before sharing was first turned on is in the chest once")
{
	Session s{ Options(false) };
	s.guest.holders[CHEST][STIMPAK] = 1;  // the friend's own
	s.host.Take(s.f, CHEST, STIMPAK, 4);
	s.Settle(2);
	s.host.Put(s.f, CHEST, STIMPAK, 4);
	s.Settle(2);
	CHECK(s.host.In(CHEST, STIMPAK) == 5);
	CHECK(s.guest.In(CHEST, STIMPAK) == 5);  // theirs, and the 4 as any loot
	Turn(s.f, true);
	s.Settle();
	s.guest.OpenMenu(s.f, CHEST);
	s.Settle();
	CHECK(s.host.In(CHEST, STIMPAK) == 6);  // the host's 5 and the friend's own
	CHECK(s.guest.In(CHEST, STIMPAK) == 6);
	s.guest.CloseMenu(s.f);
	s.Settle(2);
	CHECK(s.guest.In(CHEST, STIMPAK) == 4);  // never taken away
	s.Share();  // looked into again
	CHECK(s.host.In(CHEST, STIMPAK) == 6);
	Turn(s.f, false);
	s.Settle();
	CHECK(s.host.In(CHEST, STIMPAK) == 5);
	CHECK(s.guest.In(CHEST, STIMPAK) == 5);
	Turn(s.f, true);
	s.Settle();
	s.Share();
	CHECK(s.host.In(CHEST, STIMPAK) == 6);
}

TEST("storage pile: what a friend put in before sharing was first turned on is theirs, once, also from a save and a file")
{
	Session s{ Options(false) };
	s.guest.Put(s.f, CHEST, WATER, 3);
	s.Settle(2);
	CHECK(s.host.In(CHEST, WATER) == 3);
	const auto save = s.guest.SaveGame(s.f);
	Turn(s.f, true);
	s.Settle();
	CHECK(s.host.In(CHEST, WATER) == 0);
	s.Share();
	CHECK(s.host.In(CHEST, WATER) == 5);
	CHECK(s.guest.In(CHEST, WATER) == 0);
	s.guest.LoadGame(s.f, save);  // from before the switch: told again what the host's chest gave back
	s.Settle();
	s.Share();
	CHECK(s.host.In(CHEST, WATER) == 5);
	CHECK(s.Total(WATER) == 5);
	s.Leave();
	s.Settle();
	CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
	CHECK(s.guest.In(CHEST, WATER) == 5);
	CHECK(s.host.In(CHEST, WATER) == 0);
}

TEST("storage pile: a world from before 0.44.0 counted none of the session's puts, and they are in the chest once all the same")
{
	Session s{ Options(false) };
	s.guest.holders[CHEST][STIMPAK] = 1;  // the friend's own
	s.host.Take(s.f, CHEST, STIMPAK, 4);
	s.Settle(2);
	s.host.Put(s.f, CHEST, STIMPAK, 4);
	s.guest.Put(s.f, CHEST, WATER, 3);
	s.Settle(2);
	CHECK(s.guest.In(CHEST, STIMPAK) == 5);
	CHECK(s.guest.In(CHEST, WATER) == 5);
	s.guest.mirrored = {};  // an older version's save
	auto save = s.guest.SaveGame(s.f);
	CHECK(save.mirrored.All().empty());
	for (const bool loaded : { false, true }) {
		if (loaded) {
			s.guest.LoadGame(s.f, save);
			s.Settle();
		} else {
			Turn(s.f, true);
			s.Settle();
		}
		s.guest.OpenMenu(s.f, CHEST);
		s.Settle();
		CHECK(s.host.In(CHEST, STIMPAK) == 6);  // the host's 5 and the friend's own
		CHECK(s.host.In(CHEST, WATER) == 5);    // the friend's 2 and the 3 they put in, theirs alone since the claim
		s.guest.CloseMenu(s.f);
		s.Settle(2);
		CHECK(s.guest.In(CHEST, STIMPAK) == 4);  // never taken away
		CHECK(s.guest.In(CHEST, WATER) == 0);
	}
	s.Leave();
	s.Settle();
	CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
	CHECK(s.host.In(CHEST, STIMPAK) == 5);
	CHECK(s.guest.In(CHEST, STIMPAK) == 5);
	CHECK(s.host.In(CHEST, WATER) == 0);
	CHECK(s.guest.In(CHEST, WATER) == 5);
}

TEST("storage pile: a chest given back and claimed again, its things taken in between, doubles nothing for a friend's older world")
{
	Session s{ Options(false) };
	s.host.Take(s.f, CHEST, STIMPAK, 4);
	s.Settle(2);
	s.host.Put(s.f, CHEST, STIMPAK, 4);
	s.Settle(2);
	CHECK(s.guest.In(CHEST, STIMPAK) == 4);  // the host's 4, in the friend's copy too
	s.guest.mirrored = {};                   // an older version's save
	Turn(s.f, true);
	s.Settle();
	s.host.Take(s.f, CHEST, STIMPAK, 4);  // from the shared chest: the friend's own copy keeps its 4
	s.Settle(2);
	CHECK(s.host.In(CHEST, STIMPAK) == 1);
	CHECK(s.guest.In(CHEST, STIMPAK) == 4);
	s.host.GiveBack(s.f, CHEST);
	s.Settle();
	CHECK(s.f.Logged("given back by the host's game"));
	s.host.OwnAgain(CHEST);
	s.Settle();
	s.guest.OpenMenu(s.f, CHEST);
	s.Settle();
	CHECK(s.guest.storage.State().Viewing());
	CHECK(s.host.In(CHEST, STIMPAK) == 1);  // not 5
}

TEST("storage pile: a friend's put the host's chest kept, as the host had taken as many before, isn't theirs as well")
{
	Session s{ Options(false) };
	s.host.Take(s.f, CHEST, STIMPAK, 4);  // the friend's copy has none: this leaves no trace there
	s.Settle(2);
	s.guest.carried[STIMPAK] = 4;
	s.guest.Put(s.f, CHEST, STIMPAK, 4);
	s.Settle(2);
	Turn(s.f, true);
	s.Settle();
	s.Share();
	CHECK(s.host.In(CHEST, STIMPAK) == 5);
	CHECK(s.guest.In(CHEST, STIMPAK) == 4);
}

TEST("storage pile: rule filekept: a host's game that quits unasked keeps everybody's share in the session file, whatever the rule is next time")
{
	for (const bool shared : { true, false }) {
		TempSessionFile file;
		auto            options = Options();
		options.sessionFile = file.path.string();
		std::optional<Game::Save> hostSave;
		std::optional<Game::Save> guestSave;
		{
			Session s{ options };
			s.Share();
			CHECK(s.host.In(CHEST, WATER) == 2);
			hostSave = s.host.SaveGame(s.f);
			guestSave = s.guest.SaveGame(s.f);
			s.guest.Disconnect(s.f);
		}
		const auto saved = SessionFile::Load(file.path);
		REQUIRE(saved);
		CHECK(saved->HasPile());

		auto next = Options(shared);
		next.sessionFile = file.path.string();
		Fixture f{ next };
		Game    host{ HOST_PEER, HOST_ID };
		Game    guest{ FRIEND_PEER, FRIEND_ID };
		f.fake->SetLocal(HOST_PEER);
		host.host = true;
		Ready(host);
		Ready(guest);
		host.Restart(*hostSave);
		guest.Restart(*guestSave);
		host.Join(f, "Host");
		guest.Join(f, "Guest");
		SettleAll(f, { &host, &guest }, 5);
		CHECK(host.In(CHEST, WATER) == (shared ? 2 : 0));  // with the rule off their share came as they joined
		CHECK(!guest.storage.Leave());
		guest.Frame(f);
		SettleAll(f, { &host, &guest });
		CHECK(HandedOut(f, { &host, &guest }, guest));
		CHECK(guest.In(CHEST, WATER) == 2);
		CHECK(host.In(CHEST, WATER) == 0);
		CHECK(host.In(CHEST, STIMPAK) == 5);
		CHECK(guest.Carried(WATER) == 3);
	}
}

TEST("storage pile: with the rule off a share waits for the host's chest to load, saved and loaded in between, and is what there was")
{
	TempSessionFile file;
	auto            options = Options();
	options.sessionFile = file.path.string();
	std::optional<Game::Save> hostSave;
	std::optional<Game::Save> guestSave;
	{
		Session s{ options };
		s.Share();
		hostSave = s.host.SaveGame(s.f);
		guestSave = s.guest.SaveGame(s.f);
		s.guest.Disconnect(s.f);
	}
	auto next = Options(false);
	next.sessionFile = file.path.string();
	Fixture f{ next };
	Game    host{ HOST_PEER, HOST_ID };
	Game    guest{ FRIEND_PEER, FRIEND_ID };
	f.fake->SetLocal(HOST_PEER);
	host.host = true;
	Ready(host);
	Ready(guest);
	host.Restart(*hostSave);
	guest.Restart(*guestSave);
	host.away.insert(CHEST);
	guest.holderFacts[CHEST].storage = false;  // in their game it is no storage (a settlement the host owns): ordinary loot now
	guest.holders[CHEST][WATER] = 4;  // put there by themselves since: nobody's share, and no change of the pile's touches it
	host.Join(f, "Host");
	guest.Join(f, "Guest");
	SettleAll(f, { &host, &guest });
	CHECK(guest.In(CHEST, WATER) == 4);
	host.LoadGame(f, host.SaveGame(f));  // the take waits in the save
	SettleAll(f, { &host, &guest }, 2);
	host.holders[CHEST][WATER] = 1;
	host.away.erase(CHEST);
	host.Wait(f, std::chrono::seconds{ 1 });
	SettleAll(f, { &host, &guest });
	CHECK(guest.In(CHEST, WATER) == 5);
	CHECK(host.In(CHEST, WATER) == 0);
}

TEST("storage pile: the server lost the end of its log: a stash that went in there is the friend's own again, a share handed out there is not")
{
	Session s;
	s.Share();
	CHECK(s.guest.In(CHEST, WATER) == 0);
	s.guest.storage.OnTotals({}, 0, false);
	CHECK(s.guest.In(CHEST, WATER) == 2);
	s.guest.storage.OnTotals({}, 0, false);  // once
	CHECK(s.guest.In(CHEST, WATER) == 2);
	Session t;
	t.Share();
	t.Leave();
	t.Settle();
	CHECK(t.guest.In(CHEST, WATER) == 2);
	t.guest.storage.OnTotals({ true, 0, { { CHEST, WATER, 2 } } }, 0, false);
	CHECK(t.guest.In(CHEST, WATER) == 0);
}

TEST("storage pile: rule net: a round gone from the log leaves nothing behind in a host's save from the middle of it, nor in a friend's")
{
	Session s;
	s.Share();
	const auto host = s.host.SaveGame(s.f);
	const auto guest = s.guest.SaveGame(s.f);
	CHECK(host.holders.at(CHEST).at(WATER) == 2);
	s.Leave();
	s.Settle();
	CHECK(s.guest.In(CHEST, WATER) == 2);
	s.guest.Disconnect(s.f);
	s.guest.Join(s.f, "Guest");
	s.Settle();
	s.host.LoadGame(s.f, host);
	CHECK(s.host.In(CHEST, WATER) == 2);
	s.Settle();
	CHECK(s.host.In(CHEST, WATER) == 0);
	s.guest.LoadGame(s.f, guest);
	CHECK(s.guest.In(CHEST, WATER) == 0);
	s.Settle();
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.Total(WATER) == 5);
}

TEST("storage pile: a friend who comes and goes again and again never fills the session's log, nor does a restart forget what left it")
{
	TempSessionFile file;
	auto            options = Options();
	options.maxWorldEntries = 15;  // the pile may use 5: one item, with its way back
	options.sessionFile = file.path.string();
	std::optional<Game::Save> hostSave;
	std::optional<Game::Save> guestSave;
	std::optional<Game::Save> middle;  // of the host's, with the stash in their chest
	for (int run = 0; run < 2; ++run) {
		Session s{ options, hostSave, guestSave };
		for (int visit = 0; visit < 6; ++visit) {
			s.Share();
			CHECK(s.host.In(CHEST, WATER) == 2);
			CHECK(s.guest.In(CHEST, WATER) == 0);
			if (!middle) {
				middle = s.host.SaveGame(s.f);
			}
			s.Leave();
			s.Settle();
			CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
			CHECK(s.guest.In(CHEST, WATER) == 2);
			CHECK(s.host.In(CHEST, WATER) == 0);
			s.guest.Disconnect(s.f);
			s.guest.Join(s.f, "Guest");
			s.Settle(2);
		}
		CHECK(s.guest.Noticed(Notice::kPileFull) == 0);
		// The host's oldest save from the middle of a round, and the stash still in the pile as the host's game quits.
		s.host.LoadGame(s.f, *middle);
		s.Settle();
		CHECK(s.host.In(CHEST, WATER) == 0);
		s.Share();
		CHECK(s.host.In(CHEST, WATER) == 2);
		hostSave = s.host.SaveGame(s.f);
		guestSave = s.guest.SaveGame(s.f);
	}
	const auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	CHECK(saved->containerChanges.size() > 15);
	CHECK(std::ranges::count_if(saved->containerChanges, [](const auto& a_change) { return !Protocol::IsBlank(a_change); }) <= 6);
}

TEST("storage pile: rule answer: a save loaded before the last world's answer came takes nothing from that answer")
{
	Session    s;
	const auto before = s.guest.SaveGame(s.f);  // no count of its own yet
	s.Share();
	s.guest.Disconnect(s.f);
	s.guest.Join(s.f, "Guest");
	s.guest.LoadGame(s.f, before);  // what the join asked for is still on its way
	CHECK(s.guest.In(CHEST, WATER) == 2);
	s.Settle();
	CHECK(s.guest.In(CHEST, WATER) == 0);
	CHECK(s.host.In(CHEST, WATER) == 2);
	s.Leave();
	s.Settle();
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.Total(WATER) == 5);
}

TEST("storage pile: a save with an older record, or none, has no count of its own: it loses nothing")
{
	// From before the stash went in, and one an older version loaded and saved again since, which keeps no count.
	for (const bool rewritten : { false, true }) {
		Session s;
		auto    save = s.guest.SaveGame(s.f);
		s.Share();
		if (rewritten) {
			save = s.guest.SaveGame(s.f);
		}
		save.pile = {};
		s.guest.LoadGame(s.f, save);
		s.Settle();
		CHECK(s.guest.In(CHEST, WATER) == 0);
		CHECK(s.host.In(CHEST, WATER) == 2);
		CHECK(s.Total(WATER) == 5);
		s.Leave();
		s.Settle();
		CHECK(s.guest.In(CHEST, WATER) == 2);
		CHECK(s.host.In(CHEST, WATER) == 0);
	}
	// The host's too.
	Session s;
	s.Share();
	auto save = s.host.SaveGame(s.f);
	save.pile = {};
	s.host.LoadGame(s.f, save);
	s.Settle();
	CHECK(s.host.In(CHEST, WATER) == 2);
	CHECK(s.Total(WATER) == 5);
}

namespace
{
	// A settle the server can't do, as it needs two changes and there is room for one, with a move the session never numbered. The
	// friend's waters are in the chest (2, and 1 found later), and the tape they found in between; another player took one water.
	// first: the save from before either was found. between: from before the water was. Either has the move unanswered.
	struct Undone
	{
		Session                   s;
		Game                      other{ OTHER_PEER, OTHER_ID };
		std::optional<Game::Save> first;
		std::optional<Game::Save> between;

		// a_move: waters the friend puts into the chest (< 0: takes out) as nobody hears of it. a_logEnd: the log's limit, that the
		// host's other moves fill but for one change (0: what limits is the friend's own share of it).
		Undone(const Server::Options& a_options, std::int64_t a_move, std::size_t a_logEnd) :
			s(a_options)
		{
			Ready(other);
			other.Join(s.f, "Other");
			Settle(3);
			s.Share();
			s.guest.OpenMenu(s.f, CHEST);
			Settle(2);
			if (a_move < 0) {
				s.guest.Take(s.f, CHEST, WATER, -a_move, false);
			} else {
				s.guest.Put(s.f, CHEST, WATER, a_move, false);
			}
			s.guest.FlushLoot();
			s.guest.outbox.clear();
			s.guest.CloseMenu(s.f);
			REQUIRE(s.guest.storage.State().InFlight() == 1);
			first = s.guest.SaveGame(s.f);
			Finds(TAPE);
			between = s.guest.SaveGame(s.f);
			Finds(WATER);
			CHECK(s.host.In(CHEST, WATER) == 3);
			CHECK(s.host.In(CHEST, TAPE) == 1);
			other.OpenMenu(s.f, CHEST);
			Settle(2);
			other.Take(s.f, CHEST, WATER, 1);
			Settle(2);
			other.CloseMenu(s.f);
			if (a_logEnd != 0) {
				constexpr std::size_t waysBack = 4;  // the log keeps two changes for each of the friend's two shares
				s.host.holders[LOOSE][STIMPAK] = 1000;
				for (auto used = Numbered(); used + waysBack + 1 < a_logEnd; ++used) {
					s.host.Take(s.f, LOOSE, STIMPAK, 1);
				}
				Settle(2);
				REQUIRE(Numbered() + waysBack + 1 == a_logEnd);
			}
			CHECK(s.host.In(CHEST, WATER) == 2);
			CHECK(Waters() == 6 - a_move);  // the one found, too; and the move is in the friend's world alone
		}

		void Settle(int a_rounds = 4) { SettleAll(s.f, { &s.host, &s.guest, &other }, a_rounds); }

		void Finds(std::uint32_t a_item)
		{
			s.guest.holders[CHEST][a_item] += 1;
			s.guest.OpenMenu(s.f, CHEST);
			Settle(2);
			s.guest.CloseMenu(s.f);
			Settle(1);
		}

		[[nodiscard]] std::size_t  Numbered() const { return s.host.loot.Numbers().Numbers().Next(); }
		[[nodiscard]] std::int64_t Waters() const { return s.Total(WATER) + other.Carried(WATER) + Own(other, WATER); }

		// The first save's settle can't be done; the other's, which needs one change, can.
		void LoadBoth()
		{
			const auto numbered = Numbered();
			s.guest.LoadGame(s.f, *first);
			Settle();
			CHECK(s.guest.Noticed(Notice::kSettleCut) == 1);
			CHECK(s.f.Logged("can't all be put right (2 changes"));
			CHECK(Numbered() == numbered);
			CHECK(s.host.In(CHEST, WATER) == 2);
			CHECK(s.guest.Carried(WATER) == 3);  // the move is undone in their world
			CHECK(s.guest.storage.State().InFlight() == 0);
			s.guest.LoadGame(s.f, *between);
			Settle();
			CHECK(s.guest.Noticed(Notice::kSettleCut) == 1);
		}
	};
}

TEST("storage pile: a settle the session's log has no room for: the take sent late with it is undone too, and once a settle fits there is every item once")
{
	auto options = Options();
	options.maxWorldEntries = 60;
	Undone u{ options, -2, 60 };
	u.LoadBoth();
	CHECK(u.other.Carried(WATER) == 1);
	CHECK(u.Waters() == 5);  // neither save has found the sixth
	CHECK(u.s.Total(TAPE) == 1);
}

TEST("storage pile: a settle past the friend's own share of the log: the take sent late with it is undone too, and once a settle fits there is every item once")
{
	auto options = Options();
	options.maxContainerChangesPerPlayer = 1;
	Undone u{ options, -2, 0 };
	u.LoadBoth();
	CHECK(u.other.Carried(WATER) == 1);
	CHECK(u.Waters() == 5);
	CHECK(u.s.Total(TAPE) == 1);
}

TEST("storage pile: a put sent late with a settle that isn't done is back with the friend, once, and nothing is short after the next settle")
{
	auto options = Options();
	options.maxContainerChangesPerPlayer = 1;
	Undone u{ options, 3, 0 };
	u.LoadBoth();
	CHECK(u.Waters() == 5);
	CHECK(u.s.Total(TAPE) == 1);
}

TEST("storage pile: two friends' stashes in one pile, moved about by everybody: every item is somebody's, once")
{
	Session s;
	Game    other{ OTHER_PEER, OTHER_ID };
	Ready(other);
	other.holders[CHEST][WATER] = 7;
	other.Join(s.f, "Other");
	const auto all = { &s.host, &s.guest, &other };
	SettleAll(s.f, all, 3);
	s.guest.OpenMenu(s.f, CHEST);
	other.OpenMenu(s.f, CHEST);
	SettleAll(s.f, all, 3);
	CHECK(s.host.In(CHEST, WATER) == 9);
	CHECK(s.guest.In(CHEST, WATER) == 9);
	CHECK(other.In(CHEST, WATER) == 9);
	const auto total = [&] { return s.Total(WATER) + other.Carried(WATER) + Own(other, WATER); };
	CHECK(total() == 12);
	s.guest.Take(s.f, CHEST, WATER, 4);  // 2 of their own, 2 of the other's
	other.Take(s.f, CHEST, WATER, 1);
	s.host.Take(s.f, CHEST, WATER, 1);
	SettleAll(s.f, all, 3);
	CHECK(total() == 12);
	CHECK(s.host.In(CHEST, WATER) == 3);
	s.Leave();
	SettleAll(s.f, all);
	CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
	CHECK(s.guest.In(CHEST, WATER) == 0);
	other.menu.reset();
	CHECK(!other.storage.Leave());
	other.Frame(s.f);
	SettleAll(s.f, all);
	CHECK(other.In(CHEST, WATER) == 3);
	CHECK(s.host.In(CHEST, WATER) == 0);
	CHECK(total() == 12);
}

#ifndef F4MP_PILE_SEEDS
#define F4MP_PILE_SEEDS 12
#endif

TEST("storage pile: sharing is first turned on where the friend's own game doesn't see storage: what the host put there isn't theirs")
{
	for (const bool taken : { false, true }) {  // the settlement is theirs too by then
		Session s{ Options(false) };
		s.guest.holderFacts[CHEST].storage = false;
		s.host.holders[CHEST] = {};
		s.guest.holders[CHEST] = {};
		s.host.carried[STIMPAK] = 5;
		s.guest.carried[WATER] = 7;
		s.Settle(2);
		s.host.Put(s.f, CHEST, STIMPAK, 5);
		s.guest.Put(s.f, CHEST, WATER, 7);
		s.Settle(2);
		CHECK(s.guest.In(CHEST, STIMPAK) == 5);
		s.guest.holderFacts[CHEST].storage = taken;
		Turn(s.f, true);
		s.Settle(3);
		s.guest.OpenMenu(s.f, CHEST);
		s.Settle(3);
		CHECK(s.host.In(CHEST, STIMPAK) == 5);
		CHECK(s.host.In(CHEST, WATER) == 7);
		CHECK(s.guest.In(CHEST, STIMPAK) == 5);
		CHECK(s.guest.In(CHEST, WATER) == 7);
	}
}

// A friend whose settlement it isn't has it as ordinary loot: a take of another's takes from their copy whatever it holds, so what
// their world had there of its own may go with it, but nothing may be there twice.
TEST("storage pile: everybody takes and puts before sharing is first turned on: then the chest holds every item once")
{
	for (std::uint32_t seed = 1; seed <= F4MP_PILE_SEEDS; ++seed) {
		std::uint32_t state = seed * 2654435761u;
		const auto    next = [&](std::uint32_t a_below) { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state % a_below; };
		const auto    loot = seed % 4;  // 1 the guest's world has it as loot, 2 the other's too, 3 the guest's until midway
		Session       s{ Options(false) };
		Game          other{ OTHER_PEER, OTHER_ID };
		Ready(other);
		s.host.holders[CHEST][WATER] = next(6);
		s.guest.holders[CHEST][WATER] = next(6);
		other.holders[CHEST][WATER] = next(6);
		s.guest.holderFacts[CHEST].storage = loot == 0;
		other.holderFacts[CHEST].storage = loot != 2;
		const bool ownLoot = loot != 0 && next(2) == 0;  // with things of its own there
		if (loot != 0 && !ownLoot) {
			s.guest.holders[CHEST] = {};
			if (loot == 2) {
				other.holders[CHEST] = {};
			}
		}
		s.host.carried[WATER] = 3;
		other.carried[WATER] = 3;
		const auto want = s.host.In(CHEST, WATER) + s.guest.In(CHEST, WATER) + other.In(CHEST, WATER) + 9;
		other.Join(s.f, "Other");
		const auto all = { &s.host, &s.guest, &other };
		SettleAll(s.f, all, 3);
		for (int step = 0; step < 14; ++step) {
			if (loot == 3 && step == 7) {
				s.guest.holderFacts[CHEST].storage = true;
			}
			auto&      game = **(all.begin() + next(3));
			const auto count = 1 + static_cast<std::int64_t>(next(4));
			if (next(2) == 0) {
				game.Put(s.f, CHEST, WATER, count);
			} else {
				game.Take(s.f, CHEST, WATER, count);
			}
			SettleAll(s.f, all, 2);
			if (&game != &s.host && next(5) == 0) {  // saved and loaded at once: the counts are kept with the save
				game.LoadGame(s.f, game.SaveGame(s.f));
				SettleAll(s.f, all, 2);
			}
		}
		Turn(s.f, true);
		SettleAll(s.f, all, 3);
		for (auto* game : { &s.guest, &other }) {
			game->OpenMenu(s.f, CHEST);
			SettleAll(s.f, all, 3);
			game->CloseMenu(s.f);
			SettleAll(s.f, all, 2);
		}
		const auto chest = s.host.In(CHEST, WATER);
		const auto total = chest + s.host.Carried(WATER) + s.guest.Carried(WATER) + other.Carried(WATER);
		if (ownLoot ? total > want : total != want) {
			std::printf("seed %u: %lld waters, not %lld: chest %lld, guest's copy %lld, other's %lld\n", seed, static_cast<long long>(total), static_cast<long long>(want), static_cast<long long>(chest),
				static_cast<long long>(Own(s.guest, WATER)), static_cast<long long>(Own(other, WATER)));
		}
		CHECK((ownLoot ? total <= want : total == want));
	}
}

TEST("storage pile: two friends and the host save, load, take, put and leave at any moment: nothing is lost, and nothing had twice but what is logged")
{
	for (std::uint32_t seed = 1; seed <= F4MP_PILE_SEEDS; ++seed) {
		std::uint32_t state = seed * 2654435761u;
		const auto    next = [&](std::uint32_t a_below) { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state % a_below; };
		Session       s;
		Game          other{ OTHER_PEER, OTHER_ID };
		Ready(other);
		other.holders[CHEST][WATER] = 4;
		other.Join(s.f, "Other");
		const auto all = { &s.host, &s.guest, &other };
		SettleAll(s.f, all, 3);
		std::map<Game*, std::vector<std::pair<Game::Save, int>>> saves;  // with what that world had found by then
		std::map<Game*, int>                                     found;
		for (auto* game : all) {
			saves[game].push_back({ game->SaveGame(s.f), 0 });
		}
		bool shared = true;
		for (int step = 0; step < 16; ++step) {
			auto& game = **(all.begin() + next(3));
			switch (next(8)) {
			case 0:
			case 1:
				if (&game != &s.host) {
					game.unloaded.clear();  // to look into it they are there
					game.OpenMenu(s.f, CHEST);
					SettleAll(s.f, all, static_cast<int>(next(3)));
					if (const auto has = game.Carried(WATER); has > 0 && next(2) == 0) {
						game.Put(s.f, CHEST, WATER, 1 + next(static_cast<std::uint32_t>(has)));  // also with the chest showing nothing yet
						SettleAll(s.f, all, static_cast<int>(next(2)));
					}
					game.CloseMenu(s.f);
				}
				break;
			case 2:
				saves[&game].push_back({ game.SaveGame(s.f), found[&game] });
				break;
			case 3: {
				const auto& save = saves[&game][next(static_cast<std::uint32_t>(saves[&game].size()))];
				game.LoadGame(s.f, save.first);
				found[&game] = save.second;
				break;
			}
			case 5:
				if (&game != &s.host && !game.storage.State().Viewing() && game.unloaded.empty()) {
					game.holders[CHEST][WATER] += 1;
					++found[&game];
				}
				break;
			case 6:  // they walk away from their chest, or back
				if (&game != &s.host && !game.unloaded.erase(CHEST)) {
					game.unloaded.insert(CHEST);
				}
				break;
			case 7:  // the host turns the switch
				Turn(s.f, shared = !shared);
				break;
			case 4:
				if (&game != &s.host) {
					game.menu.reset();
					game.storage.Leave();
					game.Frame(s.f);
					SettleAll(s.f, all, static_cast<int>(next(5)));
					game.Disconnect(s.f);
					game.Join(s.f, &game == &s.guest ? "Guest" : "Other");
				}
				break;
			default:
				break;
			}
			SettleAll(s.f, all, static_cast<int>(next(3)));
		}
		SettleAll(s.f, all, 6);
		for (auto* game : { &s.guest, &other }) {
			game->menu.reset();
			game->storage.Leave();
			game->Frame(s.f);
		}
		SettleAll(s.f, all, 6);
		s.guest.unloaded.clear();
		other.unloaded.clear();
		SettleAll(s.f, all, 2);
		const auto total = s.Total(WATER) + other.Carried(WATER) + Own(other, WATER);
		const auto want = 9 + found[&s.guest] + found[&other];
		if (total != want) {
			std::printf("seed %u: %lld waters, not %d: host %lld, guest %lld + %lld, other %lld\n", seed, static_cast<long long>(total), want, static_cast<long long>(s.host.In(CHEST, WATER)),
				static_cast<long long>(Own(s.guest, WATER)), static_cast<long long>(s.guest.Carried(WATER)), static_cast<long long>(Own(other, WATER)));
		}
		CHECK(total == want);  // nobody used any here, so nothing may be had twice either
		CHECK(s.host.In(CHEST, WATER) == 0);
		CHECK(s.host.In(CHEST, STIMPAK) == 5);
	}
}

// ---- what NPCs in the host's game take (kReportOthersTook) ----------------------------------------------------------

namespace
{
	constexpr std::uint32_t SETTLER = 0x0001'F010;

	std::size_t Told(const Session& a_session) { return a_session.host.loot.Stats().othersTook; }

	// An NPC of the host's game takes from the chest, or from it as a workbench.
	void NpcTakes(Session& a_session, bool a_bench, std::uint32_t a_item, std::int64_t a_count)
	{
		a_session.host.npcs.insert(SETTLER);
		if (a_bench) {
			a_session.host.NpcTakesAtBench(a_session.f, SETTLER, CHEST, a_item, a_count);
		} else {
			a_session.host.Takes(a_session.f, SETTLER, CHEST, a_item, a_count);
		}
	}

	void MakeBench(Session& a_session)
	{
		for (auto* game : { &a_session.host, &a_session.guest }) {
			game->holderFacts[CHEST].workshop = true;
		}
	}
}

TEST("storage pile: what an NPC takes of a friend's share is put back, at a chest and at a workbench, and they leave with all of it")
{
	for (const bool bench : { false, true }) {
		Session s;
		s.Share();
		REQUIRE(s.host.In(CHEST, WATER) == 2);
		if (bench) {
			MakeBench(s);
		}
		NpcTakes(s, bench, WATER, 2);
		s.Settle();
		CHECK(Told(s) == 1);
		CHECK(s.host.In(SETTLER, WATER) == 2);
		CHECK(s.host.In(CHEST, WATER) == 2);
		// The host's own are the host's loss.
		NpcTakes(s, bench, STIMPAK, 3);
		s.Settle();
		CHECK(s.host.In(CHEST, STIMPAK) == 2);
		if (bench) {
			for (auto* game : { &s.host, &s.guest }) {
				game->holderFacts[CHEST].workshop = false;
			}
		}
		s.Leave();
		s.Settle();
		CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
		CHECK(s.guest.In(CHEST, WATER) == 2);
		CHECK(s.host.In(CHEST, WATER) == 0);
	}
}

TEST("storage pile: an NPC's take of more than friends had puts back only theirs, split as it was, and two equal takes are two")
{
	Session s;
	Game    other{ OTHER_PEER, OTHER_ID };
	Ready(other);
	other.holders[CHEST][WATER] = 7;
	s.host.holders[CHEST][WATER] = 1;
	other.Join(s.f, "Other");
	const auto all = { &s.host, &s.guest, &other };
	SettleAll(s.f, all, 3);
	s.guest.OpenMenu(s.f, CHEST);
	other.OpenMenu(s.f, CHEST);
	SettleAll(s.f, all, 3);
	REQUIRE(s.host.In(CHEST, WATER) == 10);
	for (int i = 0; i < 2; ++i) {
		NpcTakes(s, false, WATER, 100);
		SettleAll(s.f, all, 3);
		CHECK(s.host.In(CHEST, WATER) == 9);
		CHECK(s.guest.In(CHEST, WATER) == 9);
		CHECK(other.In(CHEST, WATER) == 9);
	}
	s.guest.CloseMenu(s.f);
	other.CloseMenu(s.f);
	SettleAll(s.f, all, 2);
	s.Leave();
	SettleAll(s.f, all);
	CHECK(HandedOut(s.f, all, s.guest));
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(!other.storage.Leave());
	other.Frame(s.f);
	SettleAll(s.f, all);
	CHECK(other.In(CHEST, WATER) == 7);
	CHECK(s.host.In(CHEST, WATER) == 0);
}

TEST("storage pile: what a script moves to another container is told as no NPC's take, and nothing is put back for it")
{
	Session s;
	s.Share();
	s.host.Takes(s.f, LOOSE, CHEST, WATER, 1);
	s.Settle();
	CHECK(Told(s) == 0);
	CHECK(s.host.In(CHEST, WATER) == 1);
	CHECK(s.host.In(LOOSE, WATER) == 1);
	CHECK(s.f.LoggedSoon("they come off what friends have there"));
	// Nor an item the session doesn't share: it is nobody's share.
	s.host.items[TAPE] = { .kind = LootScope::Item::kWeapon };
	s.host.holders[CHEST][TAPE] = 1;
	NpcTakes(s, false, TAPE, 1);
	s.Settle();
	CHECK(s.host.In(SETTLER, TAPE) == 1);
	CHECK(Told(s) == 0);
	// Nor what goes to nobody: a build's or a script's own use of it.
	MakeBench(s);
	s.host.Script(s.f, CHEST, WATER, -1);
	s.Settle();
	CHECK(Told(s) == 0);
	CHECK(s.host.In(CHEST, WATER) == 0);
}

TEST("storage pile: a listing read as something was moved there is thrown away and read again, three times in a row at most")
{
	Session s;
	s.Share();
	s.host.npcs.insert(SETTLER);
	s.host.holders[CHEST][STIMPAK] = 50;
	s.host.storage.State().Unlist(CHEST);
	s.Settle(2);
	const auto listed = s.host.storage.State().Stats().listed;
	int        reads = 0;
	s.host.whileListing = [&](std::uint32_t a_holder) {
		++reads;
		s.host.holders[a_holder][STIMPAK] -= 1;
		s.host.moves.push_back({ a_holder, STIMPAK, -1, SETTLER });
	};
	s.host.storage.State().Unlist(CHEST);
	for (int i = 0; i < 3; ++i) {
		s.host.Frame(s.f);
		CHECK(s.host.storage.State().Stats().listed == listed);
	}
	CHECK(reads == 3);
	s.host.Frame(s.f);
	CHECK(reads == 4);
	CHECK(s.host.storage.State().Stats().listed == listed + 1);
	s.host.whileListing = nullptr;
	s.Settle();
	CHECK(s.host.In(CHEST, WATER) == 2);
	CHECK(s.host.In(CHEST, STIMPAK) == 46);
}

TEST("storage pile: an NPC's take told by a friend's game, or at a container the host's doesn't keep, is left out")
{
	Session s;
	s.Share();
	s.f.fake->Deliver(FRIEND_PEER, Protocol::Encode(Protocol::OthersTook{ CHEST, WATER, 2 }));
	s.Settle();
	CHECK(s.f.LoggedSoon("from a game that isn't the host's: left out"));
	CHECK(s.host.In(CHEST, WATER) == 2);
	s.f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::OthersTook{ LOOSE, WATER, 2 }));
	s.Settle();
	CHECK(s.f.LoggedSoon("at a container it doesn't keep: left out"));
	CHECK(s.host.In(CHEST, WATER) == 2);
	for (const auto& bad : { Protocol::OthersTook{ CHEST, WATER, 0 }, Protocol::OthersTook{ CHEST, WATER, -2 }, Protocol::OthersTook{ CHEST, 0, 1 }, Protocol::OthersTook{ 0, WATER, 1 },
			 Protocol::OthersTook{ CHEST, Protocol::FIRST_GEAR_NUMBER + static_cast<std::uint32_t>(Protocol::MAX_GEAR_NUMBERS), 1 }, Protocol::OthersTook{ CHEST, WATER, Protocol::MAX_ITEM_COUNT + 1 } }) {
		CHECK(!Protocol::DecodeOthersTook(Protocol::Encode(bad)));
	}
}

TEST("storage pile: with no room in the session's log what an NPC took waits, a friend who leaves waits for it, and gets it all once there is room")
{
	auto options = Options();
	options.maxWorldEntries = 30;
	Session s{ options };
	s.guest.holders[CHEST][TAPE] = 4;
	s.Share();
	REQUIRE(s.host.In(CHEST, WATER) == 2);
	REQUIRE(s.host.In(CHEST, TAPE) == 4);
	s.host.carried[STIMPAK] = 60;
	for (int i = 0; i < 40; ++i) {
		s.host.Put(s.f, LOOSE, STIMPAK, 1);
	}
	s.Settle(2);
	NpcTakes(s, false, WATER, 2);
	s.Settle(2);
	CHECK(s.f.LoggedSoon("no room to put back what an NPC took"));
	CHECK(s.host.In(CHEST, WATER) == 0);
	s.Leave();
	s.Settle(8);
	CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
	CHECK(s.guest.In(CHEST, TAPE) == 4);
	CHECK(s.guest.In(CHEST, WATER) == 2);
	CHECK(s.host.In(CHEST, WATER) == 0);
}

TEST("storage pile: an NPC's take from before a load of the host's is told once or not at all, and the friend's share is whole")
{
	for (const bool sent : { false, true }) {
		Session s;
		s.Share();
		s.host.now += std::chrono::seconds{ 1 };
		const auto before = s.host.SaveGame(s.f);
		s.host.npcs.insert(SETTLER);
		s.host.Takes(s.f, SETTLER, CHEST, WATER, 2, sent);
		if (sent) {
			s.Settle();
		}
		s.host.LoadGame(s.f, before);
		s.Settle();
		// (Told before the load, it is put back into a chest that has them again: two too many, never two too few.)
		CHECK(s.host.In(CHEST, WATER) >= 2);
		s.Leave();
		s.Settle();
		CHECK(HandedOut(s.f, { &s.host, &s.guest }, s.guest));
		CHECK(s.guest.In(CHEST, WATER) == 2);
	}
}

TEST("storage pile: a friend who looks sees an NPC's take at once, not only as the chest is listed again")
{
	Session s;
	s.Share();
	s.guest.OpenMenu(s.f, CHEST);
	s.Settle(2);
	REQUIRE(s.guest.In(CHEST, STIMPAK) == 5);
	const auto listed = s.host.storage.State().Stats().listed;
	s.f.fake->Deliver(HOST_PEER, Protocol::Encode(Protocol::OthersTook{ CHEST, STIMPAK, 2 }));  // (the message alone: no listing follows)
	s.Settle(2);
	CHECK(s.host.storage.State().Stats().listed == listed);
	CHECK(s.guest.In(CHEST, STIMPAK) == 3);
}

namespace
{
	// The chest is the friend's by the session's rules, and the host's player, who put 3 tapes in, may use it until the friend says no.
	struct FriendsChest
	{
		TempSessionFile           file;
		std::optional<Game::Save> host;
		std::optional<Game::Save> guest;

		FriendsChest()
		{
			{
				Session s{ With() };
				s.host.carried[TAPE] = 3;
				s.host.Put(s.f, CHEST, TAPE, 3);
				s.Settle();
				REQUIRE(s.Total(TAPE) == 3);
				host = s.host.SaveGame(s.f);
				guest = s.guest.SaveGame(s.f);
			}
			auto saved = SessionFile::Load(file.path);
			REQUIRE(saved);
			saved->access = { { CHEST, FRIEND_ID, SessionFile::AccessMode::kChosen, { HOST_ID } } };
			REQUIRE(SessionFile::Save(file.path, *saved));
		}

		[[nodiscard]] Server::Options With() const
		{
			auto options = Options();
			options.sessionFile = file.path.string();
			return options;
		}

		static void Shut(Session& a_s)
		{
			const auto shut = Protocol::SetStorageAccess{ CHEST, Protocol::AccessRule::kChosen, { { a_s.host.localId, false } } };
			a_s.f.fake->Deliver(FRIEND_PEER, Protocol::Encode(shut));
		}
	};
}

TEST("storage pile: the host's player loses access to a friend's container: their share is in their hands, and out of the chest, once")
{
	FriendsChest c;
	Session      s{ c.With(), c.host, c.guest };
	REQUIRE(s.host.In(CHEST, TAPE) == 3);
	REQUIRE(s.host.Carried(TAPE) == 0);
	FriendsChest::Shut(s);
	s.Settle(8);
	CHECK(s.host.In(CHEST, TAPE) == 0);
	CHECK(s.host.Carried(TAPE) == 3);
	CHECK(s.Total(TAPE) == 3);
	// A save from before it has them in the chest again: out once more, and no more than once. One from after it changes nothing.
	const auto after = s.host.SaveGame(s.f);
	s.host.LoadGame(s.f, *c.host);
	s.Settle(8);
	CHECK(s.host.In(CHEST, TAPE) == 0);
	CHECK(s.host.Carried(TAPE) == 3);
	s.host.LoadGame(s.f, after);
	s.Settle(8);
	CHECK(s.host.In(CHEST, TAPE) == 0);
	CHECK(s.host.Carried(TAPE) == 3);
}

TEST("storage pile: the host's share comes back as an NPC took of it, and as a take just like it is on its way: what the chest held, once")
{
	for (const bool npc : { false, true }) {
		FriendsChest c;
		Session      s{ c.With(), c.host, c.guest };
		FriendsChest::Shut(s);
		Sync(s.f, FRIEND_PEER);  // numbered, and the host's game hasn't read it
		if (npc) {
			s.host.npcs.insert(SETTLER);
			s.host.NpcTakes(s.f, SETTLER, CHEST, TAPE, 1);
		} else {
			s.host.Take(s.f, CHEST, TAPE, 3);
		}
		s.Settle(8);
		CHECK(s.host.In(CHEST, TAPE) == 0);
		CHECK(s.host.Carried(TAPE) == (npc ? 2 : 3));
	}
}

TEST("storage pile: the host's share waits in the chest while their inventory can't be changed, also in a save, and is theirs after")
{
	FriendsChest              c;
	std::optional<Game::Save> waiting;
	{
		Session s{ c.With(), c.host, c.guest };
		s.host.playerHere = false;
		FriendsChest::Shut(s);
		s.Settle(8);
		CHECK(s.host.In(CHEST, TAPE) == 3);
		CHECK(s.host.Carried(TAPE) == 0);
		waiting = s.host.SaveGame(s.f);
		s.host.playerHere = true;
		s.Settle(8);
		CHECK(s.host.In(CHEST, TAPE) == 0);
		CHECK(s.host.Carried(TAPE) == 3);
		s.host.LoadGame(s.f, *waiting);
		s.Settle(8);
		CHECK(s.host.In(CHEST, TAPE) == 0);
		CHECK(s.host.Carried(TAPE) == 3);
	}
	Session s{ c.With(), waiting, c.guest };
	s.Settle(8);
	CHECK(s.host.In(CHEST, TAPE) == 0);
	CHECK(s.host.Carried(TAPE) == 3);
}

TEST("storage pile: what of the host's share doesn't get into their hands stays in the chest, and comes later")
{
	for (const std::int64_t some : { 0, 2 }) {  // (none of it, or a part)
		FriendsChest c;
		Session      s{ c.With(), c.host, c.guest };
		const auto   stimpaks = s.host.In(CHEST, STIMPAK);
		REQUIRE(stimpaks > some);
		s.host.refuseHands = 1;  // refused in between: PlayerHere said yes
		s.host.refuseBut = some;
		FriendsChest::Shut(s);
		s.Settle(8);
		CHECK(s.host.refuseHands == 0);
		CHECK(s.Total(TAPE) == 3);
		CHECK(s.Total(STIMPAK) == stimpaks);
		(void)s.host.loot.Retry(CHEST, s.host);
		CHECK(s.host.In(CHEST, TAPE) == 0);
		CHECK(s.host.Carried(TAPE) == 3);
		CHECK(s.host.In(CHEST, STIMPAK) == 0);  // what was refused, whichever came first
		CHECK(s.host.Carried(STIMPAK) == stimpaks);
		CHECK(s.host.storage.State().Stats().shorts == 0u);
	}
}

TEST("storage pile: the record of the host's shares that wait reads as it was written, and one that is cut short or too long doesn't")
{
	const std::vector<std::uint32_t> waiting{ 3, 70'000, 0xFFFF'FFFE };
	const auto                       bytes = ShareRecord::Encode(waiting);
	CHECK(ShareRecord::Decode(bytes) == waiting);
	CHECK(ShareRecord::Encode({}).empty());
	for (std::size_t length = 0; length < bytes.size(); ++length) {
		CHECK(!ShareRecord::Decode(std::span{ bytes }.first(length)));
	}
	auto more = bytes;
	more.push_back(0);
	CHECK(!ShareRecord::Decode(more));
	CHECK(!ShareRecord::Decode(ShareRecord::Encode(std::vector<std::uint32_t>(ShareRecord::MAX_WAITING + 1))));
	CHECK(ShareRecord::MAX_WAITING == LootSync::Loot::MAX_PENDING);
}
