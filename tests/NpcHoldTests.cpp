// When our game keeps running an NPC (NpcHold, as NpcSync::Scan, ShouldHandOff, ApplyOwners and OnLocalInteraction use
// it), and which kills the server believes across a change of hands (Server.cpp, handleDeath: the runner, a fighter, and
// the player whose game ran it moments ago). The tests play the games against a real server: each scan's claim or
// release goes to the server, and what the server answers goes back into that game, as NpcSync does.

#include "ServerFixture.h"

#include "game/NpcClaims.h"
#include "game/NpcHold.h"

#include <cmath>
#include <optional>
#include <thread>
#include <unordered_map>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using Reason = Protocol::ClaimReason;
	using NpcHold::Clock;

	constexpr std::uint32_t GUARD = 0x00095E8A;  // a vault guard, as in the live fight this comes from
	constexpr std::uint32_t RAIDER = 0x0001F301;
	constexpr std::uint32_t NPC_SHOT = 0x0001F302;
	constexpr std::uint64_t HOST_IDENTITY = 0x1111;

	Server::Options HostedOptions()
	{
		Server::Options options;
		options.hostIdentity = HOST_IDENTITY;
		return options;
	}

	enum class Here
	{
		kAlive,  // loaded and alive: a candidate for NpcSync::Scan
		kDying,  // loaded, dead or falling
		kGone,   // unloaded
	};

	// One player's game: who it thinks runs each NPC, its claims and its holds.
	struct Game
	{
		Fixture&                                         f;
		PeerId                                           peer;
		std::uint32_t                                    id = 0;
		NpcClaims::Book                                  claims;
		NpcHold::Book                                    hold;
		std::unordered_map<std::uint32_t, std::uint32_t> owners;
		std::uint32_t                                    releases = 0;

		Game(Fixture& a_f, PeerId a_peer, std::string a_name, std::uint64_t a_identity = 0) :
			f(a_f),
			peer(a_peer)
		{
			if (a_identity == HOST_IDENTITY) {
				f.fake->SetLocal(a_peer);
			}
			id = JoinAs(f, a_peer, std::move(a_name), a_identity);
			StandAt(f, a_peer, 0, 0x3C, 0.0f, 0.0f, 0.0f);  // in the world, at the fight: the server judges kills by it
		}

		[[nodiscard]] std::uint32_t OwnerOf(std::uint32_t a_ref) const
		{
			const auto it = owners.find(a_ref);
			return it == owners.end() ? 0 : it->second;
		}

		// What the server sent, owners applied as NpcSync::ApplyOwners does; the deaths it relayed are returned.
		std::vector<Protocol::ActorDeath> Pump(Clock::time_point a_now)
		{
			std::vector<Protocol::ActorDeath> deaths;
			for (const auto& packet : Received(f, peer)) {
				if (packet.empty()) {
					continue;
				}
				if (Protocol::PeekType(packet) == MT::kActorDied) {
					const auto death = Protocol::DecodeActorDeath(packet);
					REQUIRE(death);
					deaths.push_back(*death);
					continue;
				}
				if (Protocol::PeekType(packet) != MT::kActorOwners) {
					continue;
				}
				const auto batch = Protocol::DecodeOwners(packet);
				REQUIRE(batch);
				for (const auto& entry : *batch) {
					claims.Answered(entry.refId, entry.playerId, id, a_now);
					if (entry.playerId != id) {
						hold.Forget(entry.refId);
					}
					if (entry.playerId == 0) {
						owners.erase(entry.refId);
					} else {
						owners[entry.refId] = entry.playerId;
					}
				}
			}
			return deaths;
		}

		// NpcSync::Scan for one NPC at a_now: a living one nobody runs is claimed; one we run that is no longer a
		// candidate is released unless NpcHold keeps it. a_holds false plays a game without the hold, which let one go
		// as it fell.
		void Scan(std::uint32_t a_ref, Here a_here, Clock::time_point a_now, bool a_holds = true)
		{
			bool sent = false;
			if (a_here == Here::kAlive) {
				if (const auto reason = claims.Offer(a_ref, OwnerOf(a_ref), id, false, true, a_now)) {
					f.fake->Deliver(peer, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, *reason } }));
					sent = true;
				}
			} else if (OwnerOf(a_ref) == id && !(a_holds && hold.Keep(a_ref, a_here == Here::kDying, a_now))) {
				hold.Forget(a_ref);
				owners.erase(a_ref);
				f.fake->Deliver(peer, Protocol::EncodeRelease({ a_ref }));
				++releases;
				sent = true;
			}
			claims.Expire(a_now);
			hold.Expire(a_now);
			if (sent) {
				Pump(a_now);  // (a heartbeat each: the server answers ten a second)
			}
		}

		// Our player hits the NPC (WorldSync::Frame): NpcSync::OnLocalInteraction, whose takeover claim goes for one
		// another game runs, then the health report if it lives.
		void Hits(std::uint32_t a_ref, std::optional<float> a_healthAfter, Clock::time_point a_now)
		{
			hold.Fought(a_ref, a_now);
			if (const auto owner = OwnerOf(a_ref); owner != 0 && owner != id) {
				claims.Claimed(a_ref, Reason::kInteract, a_now);
				f.fake->Deliver(peer, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, Reason::kInteract } }));
			}
			if (a_healthAfter) {
				f.fake->Deliver(peer, Protocol::Encode(Protocol::ActorHealth{ a_ref, *a_healthAfter }, MT::kReportHealth));
			}
			Pump(a_now);
		}

		// The death event, seconds after the killing blow (WorldSync::ReportDeaths): a death seen happen.
		// a_friend: the player whose blow took the last of its health in our game (never with a_killed).
		void SawDie(std::uint32_t a_ref, bool a_killed, float a_x = 100.0f, std::uint32_t a_friend = 0)
		{
			f.fake->Deliver(peer, Protocol::Encode(Protocol::ActorDeath{ .refId = a_ref, .killed = a_killed, .x = a_x, .killerId = a_friend }, MT::kReportDeath));
		}

		// The engine's dying event, as an NPC begins to fall (WorldSync::ReportFalling): reported now if NpcHold says so,
		// the corpse at a_x, with the kill as the event names it (a_killed: our player), or as the kill of the friend
		// whose blow took the last of its health here (a_friend). True if it went.
		bool BeginsToFall(std::uint32_t a_ref, bool a_killerNamed, bool a_killed, std::uint32_t a_friend = 0, float a_x = 100.0f)
		{
			if (!NpcHold::ReportAtFall(OwnerOf(a_ref) == id, a_killerNamed, a_friend != 0, false)) {
				return false;
			}
			const auto credit = NpcHold::CreditOf(a_killed, a_friend);
			SawDie(a_ref, credit.killed, a_x, credit.killerId);
			fellAt[a_ref] = a_x;
			return true;
		}

		// Its death event, at the end of the fall (WorldSync::ReportDeaths): reported then if it wasn't as it fell; else
		// the same death once more, not a kill, if the corpse came to rest elsewhere (a_x).
		void FallEnds(std::uint32_t a_ref, bool a_killed, float a_x, std::uint32_t a_friend = 0)
		{
			const auto fell = fellAt.find(a_ref);
			if (fell == fellAt.end()) {
				const auto credit = NpcHold::CreditOf(a_killed, a_friend);
				SawDie(a_ref, credit.killed, a_x, credit.killerId);
			} else if (std::abs(fell->second - a_x) > 96.0f) {
				SawDie(a_ref, false, a_x);
			}
			if (fell != fellAt.end()) {
				fellAt.erase(fell);
			}
		}

		std::unordered_map<std::uint32_t, float> fellAt;  // reported as they began to fall, from there

		// Our kill's death event (WorldSync::ReportDeaths): NpcSync::OnLocalInteraction first, whose takeover claim
		// leaves a frame before the death.
		void Kills(std::uint32_t a_ref, Clock::time_point a_now)
		{
			hold.Fought(a_ref, a_now);
			if (const auto owner = OwnerOf(a_ref); owner != 0 && owner != id) {
				f.fake->Deliver(peer, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, Reason::kInteract } }));
			}
			SawDie(a_ref, true);
		}

		// The host's check of an NPC another game now runs that is dead here (WorldSync::CheckFoundDead).
		void FoundDead(std::uint32_t a_ref)
		{
			f.fake->Deliver(peer, Protocol::Encode(Protocol::ActorDeath{ .refId = a_ref, .foundDead = true }, MT::kReportDeath));
		}

		// WorldSync::CheckFoundDead for an NPC dead in our world (a_falling: still falling): true if it was reported
		// found dead, false if left to its death event.
		bool Check(std::uint32_t a_ref, bool a_falling, Clock::time_point a_now)
		{
			if (NpcHold::LeaveToEvent(waits, a_ref, a_falling, hold.FoughtLately(a_ref, a_now), a_now)) {
				return false;
			}
			waits.Forget(a_ref);
			FoundDead(a_ref);
			return true;
		}

		NpcHold::Book waits;  // WorldSync's: checks left to the death event
	};
}

TEST("npc hold: our player's fight keeps an NPC from being handed to a nearer friend, for 10 s after the last hit")
{
	NpcHold::Book book;
	const auto    t0 = Clock::now();
	CHECK(!book.FoughtLately(GUARD, t0));
	book.Fought(GUARD, t0);
	CHECK(book.FoughtLately(GUARD, t0 + 9s));
	CHECK(!book.FoughtLately(GUARD, t0 + NpcHold::FOUGHT));
	book.Fought(GUARD, t0 + 8s);  // each hit counts afresh
	CHECK(book.FoughtLately(GUARD, t0 + 17s));
	book.Expire(t0 + 30s);
	CHECK(!book.FoughtLately(GUARD, t0 + 17s));  // forgotten

	// Never more than MAX_FOUGHT remembered: a full book makes room from fights long over, else takes no more.
	for (std::uint32_t i = 0; i < NpcHold::MAX_FOUGHT; ++i) {
		book.Fought(0x00100000 + i, t0);
	}
	book.Fought(GUARD, t0 + 1s);
	CHECK(!book.FoughtLately(GUARD, t0 + 1s));
	book.Fought(GUARD, t0 + 11s);
	CHECK(book.FoughtLately(GUARD, t0 + 11s));
	CHECK(!book.FoughtLately(0x00100000, t0 + 11s));
}

TEST("npc hold: an NPC we run that falls is kept up to 15 s for its death report; one unloaded goes at once")
{
	NpcHold::Book book;
	const auto    t0 = Clock::now();
	CHECK(!book.Keep(GUARD, false, t0));  // unloaded, disabled or deleted
	CHECK(book.Keep(GUARD, true, t0));
	CHECK(book.Keep(GUARD, true, t0 + 14s));
	CHECK(book.Dying() == 1);
	CHECK(!book.Keep(GUARD, true, t0 + NpcHold::DYING));  // its death never got out: let go
	book.Forget(GUARD);
	CHECK(book.Dying() == 0);

	// Its time starts when it falls, and only while it is still there.
	CHECK(book.Keep(GUARD, true, t0 + 20s));
	CHECK(!book.Keep(GUARD, false, t0 + 21s));  // unloaded as it fell
	CHECK(book.Keep(GUARD, true, t0 + 40s));    // a new fall: a new 15 s
	CHECK(book.Keep(GUARD, true, t0 + 54s));
	book.Clear();
	CHECK(book.Dying() == 0);
}

TEST("npc hold: the host kills a guard its game runs while the friend fights it too: the guard dies in both games")
{
	// Live: the host's game ran the guard and the friend's copy took the host's hits down to 134 health. The host's
	// killing blow made its game let the guard go as it fell; the friend's game, where it still stood, took it over;
	// and the host's game, finding it dead in a guard the friend now ran, was not believed. Dead for the host, alive
	// with 134 health for the friend. Now the host's game keeps it while it falls, and its report ends its run.
	Fixture    f{ HostedOptions() };
	Game       host{ f, 1, "Host", HOST_IDENTITY };
	Game       bob{ f, 2, "Bob" };
	const auto t0 = Clock::now();
	host.Scan(GUARD, Here::kAlive, t0);
	bob.Pump(t0);
	REQUIRE(host.OwnerOf(GUARD) == host.id);
	REQUIRE(bob.OwnerOf(GUARD) == host.id);

	host.Hits(GUARD, 0.9f, t0 + 1s);
	host.Hits(GUARD, 0.6f, t0 + 2s);
	host.Hits(GUARD, 0.36f, t0 + 3s);
	host.Hits(GUARD, std::nullopt, t0 + 4s);  // the killing blow: no health to report

	// It falls for a few seconds. The host's scans keep it; Bob's, where it stands, have nothing to claim.
	for (auto now = t0 + 4s; now < t0 + 7s; now += 250ms) {
		host.Scan(GUARD, Here::kDying, now);
		bob.Scan(GUARD, Here::kAlive, now);
	}
	CHECK(host.releases == 0);
	CHECK(bob.OwnerOf(GUARD) == host.id);
	CHECK(host.hold.Dying() == 1);

	host.SawDie(GUARD, true);
	const auto deaths = bob.Pump(t0 + 7s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == GUARD);
	CHECK(deaths[0].playerId == host.id);
	CHECK(deaths[0].killed);
	CHECK(bob.OwnerOf(GUARD) == 0);  // nobody runs a corpse
	host.Pump(t0 + 7s);
	CHECK(host.OwnerOf(GUARD) == 0);
	CHECK(host.hold.Dying() == 0);
	CHECK(!f.Logged("dropped"));
}

TEST("npc hold: a fall is reported as it begins only for an NPC our game runs whose dying event names its killer, or that a friend's blow felled")
{
	CHECK(NpcHold::ReportAtFall(true, true, false, false));
	CHECK(!NpcHold::ReportAtFall(false, true, false, false));  // a friend's game runs it: the death event, and the fight, decide
	CHECK(!NpcHold::ReportAtFall(true, false, false, false));  // nobody named (a fall, a script): no guessing
	CHECK(NpcHold::ReportAtFall(true, false, true, false));    // a friend's blow took its last health here: their kill, named
	CHECK(NpcHold::ReportAtFall(true, true, true, false));     // and whoever the dying event names hit it before
	CHECK(!NpcHold::ReportAtFall(false, false, true, false));  // (never one a friend's game runs)
	CHECK(!NpcHold::ReportAtFall(true, true, false, true));    // Dogmeat, down: he gets up
	CHECK(!NpcHold::ReportAtFall(true, false, true, true));
}

TEST("npc hold: a death our game reports is the kill of the friend whose blow felled it, else our player's when the engine names them")
{
	CHECK((NpcHold::CreditOf(true, 0) == NpcHold::Credit{ true, 0 }));
	CHECK((NpcHold::CreditOf(false, 0) == NpcHold::Credit{ false, 0 }));  // a turret's, a fall's: nobody's
	CHECK((NpcHold::CreditOf(false, 3) == NpcHold::Credit{ false, 3 }));
	// Both: the friend's damage names no attacker, so the engine names whoever hit it before, and the last blow was theirs.
	CHECK((NpcHold::CreditOf(true, 3) == NpcHold::Credit{ false, 3 }));
}

TEST("npc hold: the blow that fells an NPC is the one that takes its health from above nothing to nothing")
{
	CHECK(NpcHold::FellBy(12.0f, 0.0f));
	CHECK(NpcHold::FellBy(12.0f, -30.0f));
	CHECK(NpcHold::FellBy(0.01f, -0.5f));
	CHECK(!NpcHold::FellBy(80.0f, 40.0f));   // it still stands
	CHECK(!NpcHold::FellBy(0.0f, -25.0f));   // an overkill: it had none left
	CHECK(!NpcHold::FellBy(-10.0f, -35.0f));
	CHECK(!NpcHold::FellBy(-10.0f, 0.0f));
}

TEST("npc hold: a friend's blow that takes the last health of a protected or essential NPC is no kill: it only knocks it down")
{
	CHECK(NpcHold::FriendsBlowKills(false, false));
	CHECK(!NpcHold::FriendsBlowKills(true, false));  // protected: only the player's own kill (the engine's, not a friend's damage)
	CHECK(!NpcHold::FriendsBlowKills(false, true));  // essential: nobody's
	CHECK(!NpcHold::FriendsBlowKills(true, true));
}

TEST("npc hold: the first friend's blow that fells an NPC our game runs is the kill; an overkill or a hit on a healthy NPC records nothing")
{
	NpcHold::FriendsBlows blows;
	const auto            t0 = Clock::now();

	// A hit on a healthy NPC: nobody's blow yet.
	CHECK(!blows.Took(GUARD, 2, 100.0f, 60.0f, t0));
	CHECK(blows.On(GUARD, t0) == 0);
	CHECK(blows.Size() == 0);

	// Player 2's damage takes the last of its health; player 3's, applied in the same frame before the engine marks it
	// dead, lands on an NPC with none left and does not take the kill. Nor does a second hit of player 2's own.
	CHECK(blows.Took(GUARD, 2, 20.0f, -5.0f, t0 + 1s));
	CHECK(!blows.Took(GUARD, 3, -5.0f, -45.0f, t0 + 1s));
	CHECK(!blows.Took(GUARD, 2, -45.0f, -60.0f, t0 + 1s));
	CHECK(blows.On(GUARD, t0 + 1s) == 2);
	CHECK((NpcHold::CreditOf(true, blows.On(GUARD, t0 + 1s)) == NpcHold::Credit{ false, 2 }));

	// Our own player's blow took the raider to nothing (no damage of a friend's did): a friend's hit just after, before
	// the engine marks it dead, is not their kill, and the death is the engine's naming of our player.
	CHECK(!blows.Took(RAIDER, 3, 0.0f, -30.0f, t0 + 1s));
	CHECK(blows.On(RAIDER, t0 + 1s) == 0);
	CHECK((NpcHold::CreditOf(true, blows.On(RAIDER, t0 + 1s)) == NpcHold::Credit{ true, 0 }));

	// A recent entry is never replaced, even by a blow that would count by itself.
	CHECK(!blows.Took(GUARD, 3, 5.0f, -5.0f, t0 + 2s));
	CHECK(blows.On(GUARD, t0 + 2s) == 2);

	// Damage that names no player (the bot's) is nobody's blow, and leaves room for a friend's.
	CHECK(!blows.Took(RAIDER, 0, 10.0f, -1.0f, t0 + 2s));
	CHECK(blows.On(RAIDER, t0 + 2s) == 0);

	// Kept for KEEP and no longer: a death later than that is not that blow's, and the next felling blow is kept.
	CHECK(blows.On(GUARD, t0 + 1s + NpcHold::FriendsBlows::KEEP) == 2);
	CHECK(blows.On(GUARD, t0 + 1s + NpcHold::FriendsBlows::KEEP + 1ms) == 0);
	CHECK(blows.Took(GUARD, 3, 5.0f, 0.0f, t0 + 1s + NpcHold::FriendsBlows::KEEP + 1ms));
	CHECK(blows.On(GUARD, t0 + 12s) == 3);

	// Read once at its death and forgotten.
	blows.Forget(GUARD);
	CHECK(blows.On(GUARD, t0 + 12s) == 0);
	CHECK(blows.Took(RAIDER, 2, 1.0f, 0.0f, t0 + 12s));
	blows.Clear();
	CHECK(blows.Size() == 0);
}

TEST("npc hold: the book of friends' blows holds no more than its limit, and has room again once they are old")
{
	NpcHold::FriendsBlows blows;
	const auto            t0 = Clock::now();
	for (std::uint32_t i = 0; i < NpcHold::FriendsBlows::MAX; ++i) {
		CHECK(blows.Took(0x1000 + i, 2, 1.0f, 0.0f, t0));
	}
	CHECK(!blows.Took(GUARD, 2, 1.0f, 0.0f, t0 + 1s));
	CHECK(blows.Size() == NpcHold::FriendsBlows::MAX);
	CHECK(blows.Took(GUARD, 2, 1.0f, 0.0f, t0 + NpcHold::FriendsBlows::KEEP + 1ms));
	CHECK(blows.Size() == 1);
}

TEST("npc hold: our copy of a friend's spawn that died of its owner's own health report is left to its owner's game to report; our kill of it is ours")
{
	CHECK(NpcHold::ReportCopyDeath(false, true));    // our player's kill, or our companion's: the death event names them
	CHECK(NpcHold::ReportCopyDeath(false, false));   // nobody named and no report took its health: a death of ours alone, as before
	CHECK(!NpcHold::ReportCopyDeath(true, false));   // its owner's game said it has no health: it dies there, and they say so
	CHECK(NpcHold::ReportCopyDeath(true, true));     // a report took its health, it stood up again, and then we killed it
}

TEST("npc hold: a guard our game runs is reported dead as it begins to fall, with the dying event's kill, and its death event adds nothing")
{
	Fixture    f{ HostedOptions() };
	Game       host{ f, 1, "Host", HOST_IDENTITY };
	Game       bob{ f, 2, "Bob" };
	const auto t0 = Clock::now();
	host.Scan(GUARD, Here::kAlive, t0);
	host.Scan(RAIDER, Here::kAlive, t0);
	bob.Pump(t0);

	// Our player's shot, or a grenade that no hit named us for: the dying event names our player.
	REQUIRE(host.BeginsToFall(GUARD, true, true));
	auto early = bob.Pump(t0 + 1s);
	REQUIRE(early.size() == 1);
	CHECK(early[0].refId == GUARD);
	CHECK(early[0].playerId == host.id);
	CHECK(early[0].killed);
	CHECK(bob.OwnerOf(GUARD) == 0);

	// A turret's last shot, though our player hit the raider moments before: reported, as nobody's kill of ours.
	host.Hits(RAIDER, 0.2f, t0 + 1s);
	REQUIRE(host.BeginsToFall(RAIDER, true, false));
	early = bob.Pump(t0 + 2s);
	REQUIRE(early.size() == 1);
	CHECK(!early[0].killed);

	// The death events, 3 s on, the corpses where they began to fall: nothing more.
	host.FallEnds(GUARD, true, 100.0f);
	host.FallEnds(RAIDER, false, 150.0f);
	CHECK(bob.Pump(t0 + 4s).empty());
	CHECK(!f.Logged("dropped"));
}

TEST("npc hold: a friend's killing blow on an NPC our game runs is reported as it begins to fall, as their kill for everyone")
{
	Fixture    f{ HostedOptions() };
	Game       host{ f, 1, "Host", HOST_IDENTITY };
	Game       bob{ f, 2, "Bob" };
	Game       carol{ f, 3, "Carol" };
	const auto t0 = Clock::now();
	host.Scan(GUARD, Here::kAlive, t0);
	host.Scan(RAIDER, Here::kAlive, t0);
	bob.Pump(t0);
	carol.Pump(t0);
	host.Hits(GUARD, 0.3f, t0 + 1s);  // the host hit the guard first; nobody hit the raider before

	for (const auto ref : { GUARD, RAIDER }) {
		// Bob's blow lands on his copy; its damage reaches the host's game, where it takes the last health. The dying
		// event there names nobody (the raider), or names the host, who hit it before (the guard): either way the fall
		// is reported now, not as the host's kill, and names Bob. A robot's fall is ten seconds long: left to its death
		// event, as before the protocol version that added killerId, Bob's own report came too late to be believed and
		// nobody had the kill.
		bob.Hits(ref, std::nullopt, t0 + 2s);
		REQUIRE(host.BeginsToFall(ref, ref == GUARD, ref == GUARD, bob.id));
		for (auto* game : { &bob, &carol }) {
			const auto deaths = game->Pump(t0 + 2s);
			REQUIRE(deaths.size() == 1);
			CHECK(deaths[0].refId == ref);
			CHECK(deaths[0].playerId == host.id);  // the reporter: where the corpse comes to rest is its word
			CHECK(!deaths[0].killed);
			CHECK(deaths[0].killerId == bob.id);
			CHECK(Protocol::KillerOf(deaths[0]) == bob.id);  // the kill feed's line, and the push from his stand-in
		}

		// Bob's own death event, of his copy: the session has it dead, and nobody hears of the kill twice.
		bob.SawDie(ref, true);
		CHECK(host.Pump(t0 + 5s).empty());
		CHECK(carol.Pump(t0 + 5s).empty());
	}
	CHECK(!f.Logged("dropped"));
}

TEST("npc hold: a friend's blow that the death event alone reports (the fall was not ours to report) names them too, while the server still has them fighting it")
{
	Fixture    f{ HostedOptions() };
	Game       host{ f, 1, "Host", HOST_IDENTITY };
	Game       bob{ f, 2, "Bob" };
	Game       carol{ f, 3, "Carol" };
	const auto t0 = Clock::now();
	host.Scan(GUARD, Here::kAlive, t0);
	host.Scan(RAIDER, Here::kAlive, t0);
	bob.Pump(t0);
	carol.Pump(t0);

	bob.Hits(GUARD, std::nullopt, t0 + 1s);
	host.FallEnds(GUARD, false, 100.0f, bob.id);
	auto deaths = carol.Pump(t0 + 2s);
	REQUIRE(deaths.size() == 1);
	CHECK(Protocol::KillerOf(deaths[0]) == bob.id);
	CHECK(bob.Pump(t0 + 2s).size() == 1);

	// Carol never touched the raider: the host's game naming her gives her nothing. The death itself is the runner's word.
	host.FallEnds(RAIDER, false, 100.0f, carol.id);
	deaths = bob.Pump(t0 + 3s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == RAIDER);
	CHECK(Protocol::KillerOf(deaths[0]) == 0);
}

TEST("npc hold: a guard thrown by a blast as it falls lies where it came to rest for friends and later joiners, not where it was hit")
{
	Fixture    f{ HostedOptions() };
	Game       host{ f, 1, "Host", HOST_IDENTITY };
	Game       bob{ f, 2, "Bob" };
	const auto t0 = Clock::now();
	host.Scan(GUARD, Here::kAlive, t0);
	bob.Pump(t0);

	REQUIRE(host.BeginsToFall(GUARD, true, true, 0, 100.0f));
	auto deaths = bob.Pump(t0 + 1s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].x == 100.0f);

	// The fall over, it lies 900 units off: the same death once more, from where it lies, not a second kill.
	host.FallEnds(GUARD, true, 1000.0f);
	deaths = bob.Pump(t0 + 4s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == GUARD);
	CHECK(deaths[0].playerId == host.id);
	CHECK(!deaths[0].killed);
	CHECK(deaths[0].x == 1000.0f);

	// Said once: a repeat, or Bob's game saying where its own copy lies, goes nowhere.
	host.SawDie(GUARD, false, 2000.0f);
	bob.SawDie(GUARD, true, 3000.0f);
	CHECK(bob.Pump(t0 + 5s).empty());
	CHECK(host.Pump(t0 + 5s).empty());

	// A later joiner's corpse lies where the host's does.
	Game carol{ f, 3, "Carol" };
	deaths = carol.Pump(t0 + 6s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == GUARD);
	CHECK(deaths[0].x == 1000.0f);
}

TEST("npc hold: only the death's own reporter says where the corpse came to rest, never a player who didn't report it")
{
	Fixture    f{ HostedOptions() };
	Game       host{ f, 1, "Host", HOST_IDENTITY };
	Game       bob{ f, 2, "Bob" };
	const auto t0 = Clock::now();
	host.Scan(GUARD, Here::kAlive, t0);
	bob.Pump(t0);
	host.SawDie(GUARD, true, 100.0f);
	bob.Pump(t0 + 1s);

	bob.SawDie(GUARD, false, 5000.0f);  // as a rest would read
	CHECK(host.Pump(t0 + 2s).empty());
	Game carol{ f, 3, "Carol" };
	const auto deaths = carol.Pump(t0 + 3s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].x == 100.0f);
}

TEST("npc hold: a guard let go as it fell is still the host's kill once its death event comes, not its found-dead check")
{
	// A game without the hold, or one whose hold ran out: the guard changes hands mid-fall.
	Fixture    f{ HostedOptions() };
	Game       host{ f, 1, "Host", HOST_IDENTITY };
	Game       bob{ f, 2, "Bob" };
	const auto t0 = Clock::now();
	host.Scan(GUARD, Here::kAlive, t0);
	bob.Pump(t0);
	host.Hits(GUARD, 0.36f, t0 + 1s);
	host.Hits(GUARD, std::nullopt, t0 + 2s);
	host.Scan(GUARD, Here::kDying, t0 + 2250ms, false);
	CHECK(host.releases == 1);
	bob.Pump(t0 + 2250ms);  // told nobody runs it
	bob.Scan(GUARD, Here::kAlive, t0 + 2250ms);
	host.Pump(t0 + 2250ms);
	REQUIRE(bob.OwnerOf(GUARD) == bob.id);
	REQUIRE(host.OwnerOf(GUARD) == bob.id);

	// What the live host's game sent: found dead in a guard Bob's game runs. Not believed, as before: the host's
	// game had it alive. WorldSync's check now leaves a guard still falling to its death event.
	host.FoundDead(GUARD);
	CHECK(bob.Pump(t0 + 2500ms).empty());
	CHECK(f.Logged(std::format("death of {:08X} from player {} dropped: player {} runs it and the reporter wasn't fighting it", GUARD, host.id, bob.id)));

	host.SawDie(GUARD, true);
	const auto deaths = bob.Pump(t0 + 5s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].playerId == host.id);
	CHECK(bob.OwnerOf(GUARD) == 0);
}

TEST("npc hold: a one-shot kill by the game that ran the NPC is believed after it changed hands, for deathGrace")
{
	Server::Options options;
	options.deathGrace = 600s;  // the test moves the server's clock past it (Advance), so a busy PC can't end it early
	Fixture    f{ options };
	Game       alice{ f, 1, "Alice" };
	Game       bob{ f, 2, "Bob" };
	Game       carol{ f, 3, "Carol" };
	const auto t0 = Clock::now();
	alice.Scan(GUARD, Here::kAlive, t0);
	alice.Scan(RAIDER, Here::kAlive, t0);
	bob.Pump(t0);
	carol.Pump(t0);

	// Sneak headshots from Alice: no health report, no takeover claim (her game runs them). Her game, without the
	// hold, lets both go as they fall, and Bob's takes them over.
	alice.Hits(GUARD, std::nullopt, t0 + 1s);
	alice.Hits(RAIDER, std::nullopt, t0 + 1s);
	alice.Scan(GUARD, Here::kDying, t0 + 1250ms, false);
	alice.Scan(RAIDER, Here::kDying, t0 + 1250ms, false);
	bob.Pump(t0 + 1250ms);
	bob.Scan(GUARD, Here::kAlive, t0 + 1250ms);
	bob.Scan(RAIDER, Here::kAlive, t0 + 1250ms);
	REQUIRE(bob.OwnerOf(GUARD) == bob.id);
	REQUIRE(bob.OwnerOf(RAIDER) == bob.id);
	carol.Pump(t0 + 1250ms);

	alice.SawDie(GUARD, true);
	auto deaths = carol.Pump(t0 + 1500ms);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == GUARD);
	CHECK(deaths[0].playerId == alice.id);
	bob.Pump(t0 + 1500ms);

	// Carol never ran nor fought the raider: hers is dropped. Nor is Alice's believed once the grace is over.
	carol.SawDie(RAIDER, true);
	CHECK(bob.Pump(t0 + 1500ms).empty());
	f.Advance(601s);  // past deathGrace
	alice.SawDie(RAIDER, true);
	CHECK(carol.Pump(t0 + 2s).empty());
	CHECK(f.Logged(std::format("death of {:08X} from player {} dropped", RAIDER, carol.id)));
	bob.SawDie(RAIDER, true);  // Bob's game, which runs it, is believed as always
	deaths = carol.Pump(t0 + 2s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].playerId == bob.id);
}

TEST("npc hold: a friend takes over a raider in the middle of a fight: the old runner's killing blow still counts")
{
	Fixture    f;
	Game       alice{ f, 1, "Alice" };
	Game       bob{ f, 2, "Bob" };
	const auto t0 = Clock::now();
	alice.Scan(RAIDER, Here::kAlive, t0);
	bob.Pump(t0);
	REQUIRE(bob.OwnerOf(RAIDER) == alice.id);

	f.Advance(5100ms);  // the server's TAKEOVER_COOLDOWN: a takeover is granted now
	const auto t1 = Clock::now();
	// Alice one-shots it as Bob's shot lands: Bob's takeover reaches the server first, and Alice's game, told Bob runs
	// it now, lets it fall as a copy.
	bob.Hits(RAIDER, 0.5f, t1);
	alice.Hits(RAIDER, std::nullopt, t1);
	REQUIRE(bob.OwnerOf(RAIDER) == bob.id);
	REQUIRE(alice.OwnerOf(RAIDER) == bob.id);
	CHECK(alice.hold.Dying() == 0);  // not hers to keep

	alice.SawDie(RAIDER, true);
	const auto deaths = bob.Pump(t1 + 3s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].playerId == alice.id);
	CHECK(bob.OwnerOf(RAIDER) == 0);
	CHECK(!f.Logged("dropped"));
}

TEST("npc hold: our own hits keep a hand-off from moving a long shot's target to a nearer friend mid-fight")
{
	// NpcSync::ShouldHandOff: a friend far nearer to it than we are gets it, unless our player hit it lately.
	Fixture    f;
	Game       alice{ f, 1, "Alice" };
	Game       bob{ f, 2, "Bob" };
	const auto t0 = Clock::now();
	alice.Scan(GUARD, Here::kAlive, t0);
	bob.Pump(t0);
	alice.Hits(GUARD, 0.5f, t0 + 1s);

	const auto handOff = [&](Clock::time_point a_now) {
		if (alice.OwnerOf(GUARD) == alice.id && !alice.hold.FoughtLately(GUARD, a_now)) {
			alice.Scan(GUARD, Here::kGone, a_now);  // released, as a hand-off is
		}
	};
	for (auto now = t0 + 1s; now < t0 + 11s; now += 250ms) {
		handOff(now);
		bob.Scan(GUARD, Here::kAlive, now);
	}
	CHECK(alice.releases == 0);
	CHECK(bob.OwnerOf(GUARD) == alice.id);

	// The fight over, it goes to Bob, where it stands.
	handOff(t0 + 11s);
	bob.Pump(t0 + 11s);
	bob.Scan(GUARD, Here::kAlive, t0 + 11s);
	CHECK(alice.releases == 1);
	CHECK(bob.OwnerOf(GUARD) == bob.id);
}

TEST("npc hold: the host shoots a friend's raider dead: its found-dead check leaves the fall to the death event, its kill")
{
	// Live, every kill of the host's on an NPC the friend's game ran: its hit asked to take the raider over, the server's
	// answer (still the friend's) put it up for the found-dead check the frame it fell, and the found-dead report was
	// dropped; the death event that followed was taken for the same death. The raider fought on in the friend's game.
	Fixture    f{ HostedOptions() };
	Game       host{ f, 1, "Host", HOST_IDENTITY };
	Game       bob{ f, 2, "Bob" };
	const auto t0 = Clock::now();
	bob.Scan(RAIDER, Here::kAlive, t0);
	host.Pump(t0);
	REQUIRE(host.OwnerOf(RAIDER) == bob.id);

	host.Hits(RAIDER, 0.4f, t0 + 1s);
	host.Hits(RAIDER, std::nullopt, t0 + 2s);  // the killing blow; the takeover is refused (Bob's claim was moments ago)
	REQUIRE(host.OwnerOf(RAIDER) == bob.id);
	for (auto now = t0 + 2s; now < t0 + 5s; now += 250ms) {
		CHECK(!host.Check(RAIDER, true, now));
	}
	CHECK(bob.Pump(t0 + 5s).empty());

	host.Kills(RAIDER, t0 + 5s);
	const auto deaths = bob.Pump(t0 + 5s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == RAIDER);
	CHECK(deaths[0].playerId == host.id);
	CHECK(deaths[0].killed);
	CHECK(!deaths[0].foundDead);
	CHECK(!f.Logged("dropped"));
}

TEST("npc hold: a grenade kill of a friend's NPC is believed: the kill asks to take it over before its death goes")
{
	// A grenade's, a mine's or a fire's blows name no attacker: no hit of ours, no health report, no claim.
	Fixture    f{ HostedOptions() };
	Game       host{ f, 1, "Host", HOST_IDENTITY };
	Game       bob{ f, 2, "Bob" };
	const auto t0 = Clock::now();
	bob.Scan(RAIDER, Here::kAlive, t0);
	bob.Scan(GUARD, Here::kAlive, t0);
	host.Pump(t0);
	REQUIRE(host.OwnerOf(RAIDER) == bob.id);

	// Falling: left to the death event, which comes with our player as the killer.
	CHECK(!host.Check(RAIDER, true, t0 + 1s));
	host.Kills(RAIDER, t0 + 3s);
	const auto deaths = bob.Pump(t0 + 3s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].playerId == host.id);
	CHECK(deaths[0].killed);

	// Without the claim, the same kill was dropped.
	host.SawDie(GUARD, true);
	CHECK(bob.Pump(t0 + 3s).empty());
	CHECK(f.Logged(std::format("death of {:08X} from player {} dropped", GUARD, host.id)));
}

TEST("npc hold: a fall whose death event never comes is found dead after 15 s, and one long dead at once")
{
	Fixture    f{ HostedOptions() };
	Game       host{ f, 1, "Host", HOST_IDENTITY };
	const auto t0 = Clock::now();
	CHECK(!host.Check(GUARD, true, t0));
	CHECK(!host.Check(GUARD, true, t0 + 14s));
	CHECK(host.Check(GUARD, true, t0 + NpcHold::DYING));
	CHECK(host.waits.Dying() == 0);
	CHECK(host.Check(RAIDER, false, t0));  // a corpse from the save, nobody hit lately
	// Hit by our player lately but already lying dead: still left to the death event for a while.
	host.hold.Fought(NPC_SHOT, t0);
	CHECK(!host.Check(NPC_SHOT, false, t0 + 1s));
	CHECK(host.Check(NPC_SHOT, false, t0 + 1s + NpcHold::DYING));
}

TEST("npc hold: a spawn of ours is reported as it begins to fall as a plugin's NPC is, never one killed here for a friend's report")
{
	CHECK(NpcHold::ReportSpawnAtFall(true, false, true, false, false));
	CHECK(!NpcHold::ReportSpawnAtFall(true, true, true, false, false));   // their kill of their copy: theirs is the report
	CHECK(!NpcHold::ReportSpawnAtFall(false, false, true, false, false));  // a friend's game runs it
	CHECK(!NpcHold::ReportSpawnAtFall(true, false, false, false, false));  // nobody named
	CHECK(NpcHold::ReportSpawnAtFall(true, false, false, true, false));    // a friend's blow took its last health here: their kill
	CHECK(NpcHold::ReportSpawnAtFall(true, false, true, true, false));     // and whoever the dying event names hit it before
	CHECK(!NpcHold::ReportSpawnAtFall(true, true, false, true, false));    // (never one killed here for their report)
	CHECK(!NpcHold::ReportSpawnAtFall(true, false, true, false, true));    // down, not dead
}

TEST("npc hold: a spawn reported at its fall is not reported again at its death event; one not reported is")
{
	constexpr std::uint32_t LOCAL = 0xFF0016CD;
	constexpr std::uint32_t OTHER = 0xFF0016CE;
	NpcHold::SpawnFalls     falls;
	const auto              t0 = Clock::now();
	falls.Reported(LOCAL, t0);
	CHECK(falls.Contains(LOCAL, t0 + 3s));
	CHECK(falls.TakeReported(LOCAL, t0 + 3s));    // its death event: skipped
	CHECK(!falls.TakeReported(LOCAL, t0 + 3s));   // once
	CHECK(!falls.TakeReported(OTHER, t0 + 3s));   // never reported at its fall: its death event reports it
	CHECK(falls.Size() == 0);

	// A full book makes room from falls whose death event never came (DYING), else takes no more.
	for (std::uint32_t i = 0; i < NpcHold::SpawnFalls::MAX; ++i) {
		falls.Reported(0xFF100000 + i, t0);
	}
	falls.Reported(LOCAL, t0 + 1s);
	CHECK(!falls.Contains(LOCAL, t0 + 1s));
	falls.Reported(LOCAL, t0 + NpcHold::DYING);
	CHECK(falls.Contains(LOCAL, t0 + NpcHold::DYING));
	CHECK(falls.Size() == 1);
	falls.Clear();
	CHECK(falls.Size() == 0);
}

TEST("npc hold: a spawn's fall whose death event never came counts for nothing after 15 s, so a later spawn under its id is reported")
{
	// Our spawn's fall was reported, then its corpse unloaded mid-fall (a fast travel right after the kill): its death
	// event never came. The book is far from full. The engine gives the id to a later spawn, which dies too.
	constexpr std::uint32_t LOCAL = 0xFF0016CD;
	NpcHold::SpawnFalls     falls;
	const auto              t0 = Clock::now();
	falls.Reported(LOCAL, t0);
	CHECK(falls.Contains(LOCAL, t0 + NpcHold::DYING - 1s));
	const auto later = t0 + 2min;
	CHECK(!falls.Contains(LOCAL, later));         // the later spawn's fall is reported
	CHECK(!falls.TakeReported(LOCAL, later));     // ... or, were it not, its death event is
	CHECK(falls.Size() == 0);

	// Reported at its fall, then the later one's death event: skipped, as for any.
	falls.Reported(LOCAL, t0);
	falls.Reported(LOCAL, later);  // the later fall replaces the stale entry
	CHECK(falls.TakeReported(LOCAL, later + 3s));

	// Stale entries go at the next report, whatever the book holds.
	falls.Reported(LOCAL, t0);
	falls.Reported(0xFF0016CE, later);
	CHECK(falls.Size() == 1);
}

TEST("npc hold: our spawn reported dead as it begins to fall reaches the friend at once, and its death event adds nothing")
{
	constexpr std::uint32_t SPAWN = 0xFF0016CD;
	constexpr std::uint32_t BASE = 0x0001F2E0;
	constexpr std::uint32_t WORLD = 0x0000003C;
	Fixture                 f{ HostedOptions() };
	Game                    host{ f, 1, "Host", HOST_IDENTITY };
	Game                    bob{ f, 2, "Bob" };
	const auto              t0 = Clock::now();
	f.fake->Deliver(host.peer, Protocol::Encode(Protocol::Spawn{ 0, SPAWN, BASE, 0, WORLD, 100.0f, 0.0f, 0.0f, 0.0f }, MT::kReportSpawn));
	host.Pump(t0);
	bob.Pump(t0);
	REQUIRE(host.OwnerOf(SPAWN) == host.id);
	REQUIRE(bob.OwnerOf(SPAWN) == host.id);

	// WorldSync::ReportRuntimeFalling: our player's shot, the dying event naming them.
	NpcHold::SpawnFalls falls;
	REQUIRE(NpcHold::ReportSpawnAtFall(host.OwnerOf(SPAWN) == host.id, false, true, false, false));
	host.SawDie(SPAWN, true);
	falls.Reported(SPAWN, t0 + 1s);
	auto deaths = bob.Pump(t0 + 1s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == SPAWN);
	CHECK(deaths[0].playerId == host.id);
	CHECK(deaths[0].killed);
	CHECK(bob.OwnerOf(SPAWN) == 0);
	host.Pump(t0 + 1s);

	// ReportRuntimeDeaths, 3 s on: reported already, so nothing goes (a second report would find no spawn).
	if (!falls.TakeReported(SPAWN, t0 + 4s)) {
		host.SawDie(SPAWN, true);
	}
	CHECK(bob.Pump(t0 + 4s).empty());
	CHECK(!f.Logged("dropped"));
}

TEST("npc hold: a friend's NPC's blow that fells an NPC our game runs is nobody's kill; their companion's is theirs, as their own game counts it")
{
	// A friend's NPC (their ghoul, settler, a turret their game runs) took its last health: nobody's kill, and never our
	// player's, whom the engine names when they hit it before.
	CHECK((NpcHold::CreditOf(false, 0, true) == NpcHold::Credit{ false, 0 }));
	CHECK((NpcHold::CreditOf(true, 0, true) == NpcHold::Credit{ false, 0 }));
	// No friend's blow: our player's kill when the engine names them, as before.
	CHECK((NpcHold::CreditOf(true, 0, false) == NpcHold::Credit{ true, 0 }));

	NpcHold::FriendsBlows blows;
	const auto            t0 = Clock::now();
	// Player 2's ghoul (an NPC their game runs): kept as the felling blow, but no kill of theirs.
	CHECK(blows.Took(GUARD, 2, 20.0f, -5.0f, t0, false));
	CHECK(blows.On(GUARD, t0) == 0);
	CHECK(blows.Felled(GUARD, t0));
	CHECK(blows.FelledByTheirNpc(GUARD, t0));
	CHECK((NpcHold::CreditOf(true, blows.On(GUARD, t0), blows.FelledByTheirNpc(GUARD, t0)) == NpcHold::Credit{ false, 0 }));
	// Its fall is reported as it begins all the same (the blow is known): with nobody's kill.
	CHECK(NpcHold::ReportAtFall(true, false, blows.Felled(GUARD, t0), false));
	// A player's overkill after it doesn't take the kill: the first felling blow stands.
	CHECK(!blows.Took(GUARD, 3, -5.0f, -30.0f, t0 + 1s));
	CHECK(!blows.Took(GUARD, 3, 10.0f, -30.0f, t0 + 1s));
	CHECK(blows.On(GUARD, t0 + 1s) == 0);

	// Player 3's companion (their game credits its kills to them, CopyHealth::Credited) or player 3 themselves: theirs.
	CHECK(blows.Took(RAIDER, 3, 15.0f, 0.0f, t0, true));
	CHECK(blows.On(RAIDER, t0) == 3);
	CHECK(!blows.FelledByTheirNpc(RAIDER, t0));
	CHECK((NpcHold::CreditOf(true, blows.On(RAIDER, t0), blows.FelledByTheirNpc(RAIDER, t0)) == NpcHold::Credit{ false, 3 }));

	// Both count for KEEP alone.
	CHECK(!blows.Felled(GUARD, t0 + NpcHold::FriendsBlows::KEEP + 1ms));
	CHECK(!blows.FelledByTheirNpc(GUARD, t0 + NpcHold::FriendsBlows::KEEP + 1ms));
	CHECK(blows.On(RAIDER, t0 + NpcHold::FriendsBlows::KEEP + 1ms) == 0);
}

TEST("npc hold: a friend's kill move on an NPC our game runs makes its death their kill")
{
	NpcHold::FriendsBlows blows;
	const auto            t0 = Clock::now();

	// No damage of theirs comes: the engine's pair kills it here, naming their stand-in. The move is the blow.
	blows.KillMove(GUARD, 2, t0);
	CHECK(blows.On(GUARD, t0 + 3s) == 2);
	CHECK((NpcHold::CreditOf(false, blows.On(GUARD, t0 + 3s)) == NpcHold::Credit{ false, 2 }));

	// Over an earlier blow of another friend's: the move is what kills it.
	CHECK(blows.Took(RAIDER, 3, 20.0f, -5.0f, t0));
	blows.KillMove(RAIDER, 2, t0 + 1s);
	CHECK(blows.On(RAIDER, t0 + 1s) == 2);

	// One by an NPC their game runs: felled by their NPC, no kill of anyone's.
	NpcHold::FriendsBlows npc;
	npc.KillMove(GUARD, 2, t0, false);
	CHECK(npc.On(GUARD, t0) == 0);
	CHECK(npc.FelledByTheirNpc(GUARD, t0));

	// Nobody's (no player named): nothing kept.
	NpcHold::FriendsBlows none;
	none.KillMove(GUARD, 0, t0);
	CHECK(!none.Felled(GUARD, t0));
}
