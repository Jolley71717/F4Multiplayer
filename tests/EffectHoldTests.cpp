// What our player puts on an NPC that lasts (a pacify perk, Robotics Expert's hack, a spell or a weapon's effect) holds
// only in the game that runs the NPC, so our game takes such an NPC over and keeps it while the effect lasts
// (EffectHold, as NpcSync feeds it). The last tests play two games against a real server, as NpcHoldTests does.

#include "ServerFixture.h"

#include "game/EffectHold.h"
#include "game/NpcClaims.h"
#include "game/NpcHold.h"

#include <unordered_map>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using EffectHold::Caster;
	using EffectHold::Clock;
	using EffectHold::Facts;
	using EffectHold::Why;
	using Reason = Protocol::ClaimReason;

	constexpr std::uint32_t PROTECTRON = 0x0001F301;
	constexpr std::uint32_t RAIDER = 0x0001F302;
	constexpr std::uint32_t HOLDUP_EFFECT = 0x001D02C0;   // the hold-up effect Intimidation's spell puts on the target
	constexpr std::uint32_t MELTDOWN_CLOAK = 0x0010A0F1;  // the hacked robot's self-destruct countdown, its own ability
	constexpr std::uint32_t FRENZY = 0x00063AB1;          // the Mesmetron's, our player's cast
	constexpr std::uint64_t HOST_IDENTITY = 0x1111;

	constexpr Facts HERE{ .here = true };

	Facts With(bool a_effectOn, bool a_unconscious = false, bool a_commanded = false)
	{
		return { .here = true, .effectOn = a_effectOn, .unconscious = a_unconscious, .commanded = a_commanded };
	}
}

static_assert(EffectHold::CLAIM_INTERVAL < NpcHold::FOUGHT, "a held NPC is claimed again before its fight runs out, so no hand-off takes it and its death is believed");
static_assert(EffectHold::TOUCH_HOLD <= NpcHold::FOUGHT);

TEST("effect hold: our player's touch holds an NPC 10 s, claimed at once and every 2 s; a menu stop does not age it")
{
	EffectHold::Book book;
	const auto       t0 = Clock::now();
	CHECK(book.Judge(PROTECTRON, HERE, t0).why == Why::kNone);  // never touched: nothing
	book.Touched(PROTECTRON, t0);
	auto verdict = book.Judge(PROTECTRON, HERE, t0);
	CHECK(verdict.why == Why::kTouch);
	CHECK(verdict.claim);
	CHECK(verdict.began);
	verdict = book.Judge(PROTECTRON, HERE, t0 + 1s);
	CHECK(verdict.why == Why::kTouch);
	CHECK(!verdict.claim);
	CHECK(!verdict.began);
	CHECK(book.Judge(PROTECTRON, HERE, t0 + 2s).claim);

	// The hack's terminal on the Pip-Boy for a minute: our game stopped, the touch held all the while.
	for (auto now = t0 + 3s; now < t0 + 63s; now += 250ms) {
		book.Stopped(now);
		CHECK(book.Judge(PROTECTRON, HERE, now).why == Why::kTouch);
	}
	// The menu closed at 63 s: ten seconds more, then it goes (no effect, no state of ours on it).
	CHECK(book.Judge(PROTECTRON, HERE, t0 + 72s).why == Why::kTouch);
	CHECK(book.Judge(PROTECTRON, HERE, t0 + 73s).why == Why::kNone);
	CHECK(!book.Holds(PROTECTRON));

	// A touch over before the stop is not brought back by it.
	book.Touched(RAIDER, t0);
	book.Stopped(t0 + 11s);
	CHECK(book.Judge(RAIDER, HERE, t0 + 11s).why == Why::kNone);
}

TEST("effect hold: an effect our player cast holds the NPC while it is on; one it cast on itself only right after our touch")
{
	EffectHold::Book book;
	const auto       t0 = Clock::now();

	// The Mesmetron: our player's cast is a touch, and the effect is booked.
	CHECK(book.EffectBegan(RAIDER, FRENZY, Caster::kOurPlayer, t0));
	CHECK(book.Effects(RAIDER) == std::vector<std::uint32_t>{ FRENZY });
	CHECK(book.Judge(RAIDER, With(true), t0 + 5s).why == Why::kTouch);
	CHECK(book.Judge(RAIDER, With(true), t0 + 30s).why == Why::kEffect);
	CHECK(book.Judge(RAIDER, With(false), t0 + 31s).why == Why::kNone);  // it wore off

	// Intimidation: the activation, then the hold-up spell the target casts on itself.
	book.Touched(PROTECTRON, t0);
	CHECK(book.EffectBegan(PROTECTRON, HOLDUP_EFFECT, Caster::kItself, t0 + 1s));
	CHECK(book.EffectBegan(PROTECTRON, HOLDUP_EFFECT, Caster::kItself, t0 + 2s));  // again: booked once
	CHECK(book.Effects(PROTECTRON).size() == 1);
	CHECK(book.Judge(PROTECTRON, With(true), t0 + 5min).why == Why::kEffect);
	CHECK(book.Judge(PROTECTRON, With(true), t0 + 5min + 1s).claim == false);  // claimed at 5 min; next at +2 s
	CHECK(book.Judge(PROTECTRON, With(true), t0 + 5min + 2s).claim);

	// An NPC's own effect long after our touch, or one never touched, or anyone else's cast, is not ours.
	EffectHold::Book other;
	CHECK(!other.EffectBegan(PROTECTRON, MELTDOWN_CLOAK, Caster::kItself, t0));
	other.Touched(PROTECTRON, t0);
	CHECK(!other.EffectBegan(PROTECTRON, MELTDOWN_CLOAK, Caster::kItself, t0 + EffectHold::ATTRIBUTE_WINDOW));
	CHECK(!other.EffectBegan(PROTECTRON, FRENZY, Caster::kOther, t0));
	CHECK(!other.EffectBegan(PROTECTRON, 0, Caster::kOurPlayer, t0));
	CHECK(other.Effects(PROTECTRON).empty());
}

TEST("effect hold: the hack's self-destruct, chosen after a long read of the terminal, holds the robot until it dies")
{
	EffectHold::Book book;
	const auto       t0 = Clock::now();
	book.Touched(PROTECTRON, t0);  // the perk's Hack activation
	auto now = t0;
	for (; now < t0 + 40s; now += 250ms) {  // 40 s on the Pip-Boy's terminal
		book.Stopped(now);
		REQUIRE(book.Judge(PROTECTRON, HERE, now).why == Why::kTouch);
	}
	// The menu closes; the robot's script starts its countdown and adds its meltdown cloak a moment later.
	CHECK(book.EffectBegan(PROTECTRON, MELTDOWN_CLOAK, Caster::kItself, now + 1s));
	CHECK(book.Judge(PROTECTRON, With(true), now + 25s).why == Why::kEffect);
	// It blows up: dead, forgotten (NpcHold keeps it while it falls, and its death goes from the game that runs it).
	CHECK(book.Judge(PROTECTRON, { .here = true, .dead = true }, now + 26s).why == Why::kNone);
	CHECK(book.Size() == 0);
}

TEST("effect hold: a shutdown or a command counts only when it came after our touch")
{
	EffectHold::Book book;
	const auto       t0 = Clock::now();

	// Robotics Expert's shutdown: no effect, the robot goes unconscious.
	book.Touched(PROTECTRON, t0);
	CHECK(book.Judge(PROTECTRON, HERE, t0).why == Why::kTouch);
	CHECK(book.Judge(PROTECTRON, With(false, true), t0 + 3s).why == Why::kTouch);
	CHECK(book.Judge(PROTECTRON, With(false, true), t0 + 10min).why == Why::kUnconscious);
	CHECK(book.Judge(PROTECTRON, HERE, t0 + 10min + 1s).why == Why::kNone);  // turned on again

	// A robot already down when our player woke it ("turn on") is held by the touch alone.
	book.Touched(PROTECTRON, t0 + 20min);
	CHECK(book.Judge(PROTECTRON, With(false, true), t0 + 20min).why == Why::kTouch);
	CHECK(book.Judge(PROTECTRON, With(false, true), t0 + 21min).why == Why::kNone);

	// Intimidation's command (rank 2): the NPC becomes a commanded actor.
	book.Touched(RAIDER, t0);
	CHECK(book.Judge(RAIDER, HERE, t0).why == Why::kTouch);
	CHECK(book.Judge(RAIDER, With(false, false, true), t0 + 1h).why == Why::kCommanded);
	// One some quest already commanded when our player spoke to it is not held for it.
	EffectHold::Book other;
	other.Touched(RAIDER, t0);
	CHECK(other.Judge(RAIDER, With(false, false, true), t0).why == Why::kTouch);
	CHECK(other.Judge(RAIDER, With(false, false, true), t0 + 11s).why == Why::kNone);
	// Seen not commanded since: a command after it counts.
	other.Touched(RAIDER, t0 + 1min);
	CHECK(other.Judge(RAIDER, HERE, t0 + 1min).why == Why::kTouch);
	CHECK(other.Judge(RAIDER, With(false, false, true), t0 + 2min).why == Why::kCommanded);
}

TEST("effect hold: a turret a hacked terminal turned to our side is held while it stays friendly to our player")
{
	// The terminal's use touches the turrets it links to (EffectWatch); its choice changes their factions, no effect.
	EffectHold::Book book;
	const auto       t0 = Clock::now();
	constexpr std::uint32_t TURRET = 0x0001F303;
	book.Touched(TURRET, t0);
	CHECK(book.Judge(TURRET, { .here = true, .hostileToUs = true }, t0).why == Why::kTouch);
	for (auto now = t0 + 1s; now < t0 + 30s; now += 250ms) {
		book.Stopped(now);  // the terminal's menu
		CHECK(book.Judge(TURRET, { .here = true, .hostileToUs = true }, now).why == Why::kTouch);
	}
	CHECK(book.Judge(TURRET, HERE, t0 + 31s).why == Why::kTouch);  // turned: no longer hostile
	CHECK(book.Judge(TURRET, HERE, t0 + 1h).why == Why::kCalmed);
	CHECK(book.Judge(TURRET, { .here = true, .hostileToUs = true }, t0 + 1h + 1s).why == Why::kNone);  // hostile again

	// A friendly NPC our player talked to is never held for being friendly.
	book.Touched(RAIDER, t0);
	CHECK(book.Judge(RAIDER, HERE, t0).why == Why::kTouch);
	CHECK(book.Judge(RAIDER, HERE, t0 + 11s).why == Why::kNone);
}

TEST("effect hold: one unloaded or dead is let go at once, effects or not")
{
	EffectHold::Book book;
	const auto       t0 = Clock::now();
	CHECK(book.EffectBegan(RAIDER, FRENZY, Caster::kOurPlayer, t0));
	CHECK(book.Judge(RAIDER, { .here = false, .effectOn = true }, t0 + 1s).why == Why::kNone);
	CHECK(!book.Holds(RAIDER));
	CHECK(book.EffectBegan(RAIDER, FRENZY, Caster::kOurPlayer, t0));
	CHECK(book.Judge(RAIDER, { .here = true, .dead = true, .effectOn = true }, t0 + 1s).why == Why::kNone);
	CHECK(!book.Holds(RAIDER));
}

TEST("effect hold: the book has room for 64 NPCs and 8 effects each, and makes room from touches long over")
{
	EffectHold::Book book;
	const auto       t0 = Clock::now();
	for (std::uint32_t i = 0; i < EffectHold::MAX_NPCS; ++i) {
		book.Touched(0x00100000 + i, t0);
	}
	book.Touched(RAIDER, t0 + 1s);
	CHECK(!book.Holds(RAIDER));  // full of live touches
	CHECK(!book.EffectBegan(RAIDER, FRENZY, Caster::kOurPlayer, t0 + 1s));
	book.Touched(RAIDER, t0 + 11s);  // those touches are over: room is made
	CHECK(book.Holds(RAIDER));
	CHECK(book.Size() == 1);

	for (std::uint32_t i = 0; i < EffectHold::MAX_EFFECTS; ++i) {
		CHECK(book.EffectBegan(RAIDER, 0x00200000 + i, Caster::kOurPlayer, t0 + 12s));
	}
	CHECK(!book.EffectBegan(RAIDER, FRENZY, Caster::kOurPlayer, t0 + 12s));
	CHECK(book.Effects(RAIDER).size() == EffectHold::MAX_EFFECTS);
}

TEST("effect hold: claimed every 2 s, the NPC stays fought through a minute's menu, so no hand-off gives it away")
{
	// NpcSync claims a held NPC through OnLocalInteraction, which marks it fought (NpcHold): PauseHandOff, the distance
	// and friendly hand-offs all keep one fought lately.
	EffectHold::Book book;
	NpcHold::Book    hold;
	const auto       t0 = Clock::now();
	book.Touched(PROTECTRON, t0);
	CHECK(book.EffectBegan(PROTECTRON, HOLDUP_EFFECT, Caster::kItself, t0));
	for (auto now = t0; now < t0 + 90s; now += 250ms) {
		if (now < t0 + 60s) {
			book.Stopped(now);
		}
		if (book.Judge(PROTECTRON, With(true), now).claim) {
			hold.Fought(PROTECTRON, now);
		}
		REQUIRE(hold.FoughtLately(PROTECTRON, now));
	}
}

namespace
{
	Server::Options Options(std::chrono::milliseconds a_cooldown)
	{
		Server::Options options;
		options.hostIdentity = HOST_IDENTITY;
		options.takeoverCooldown = a_cooldown;
		return options;
	}

	// One player's game as NpcSync plays it: who runs each NPC, its claims, and its effect hold.
	struct Game
	{
		Fixture&                                         f;
		PeerId                                           peer;
		std::uint32_t                                    id = 0;
		NpcClaims::Book                                  claims;
		EffectHold::Book                                 effects;
		std::unordered_map<std::uint32_t, std::uint32_t> owners;

		Game(Fixture& a_f, PeerId a_peer, std::string a_name, std::uint64_t a_identity = 0) :
			f(a_f),
			peer(a_peer)
		{
			if (a_identity == HOST_IDENTITY) {
				f.fake->SetLocal(a_peer);
			}
			id = JoinAs(f, a_peer, std::move(a_name), a_identity);
			StandAt(f, a_peer, 0, 0x3C, 0.0f, 0.0f, 0.0f);
		}

		[[nodiscard]] std::uint32_t OwnerOf(std::uint32_t a_ref) const
		{
			const auto it = owners.find(a_ref);
			return it == owners.end() ? 0 : it->second;
		}

		// What the server sent: owners applied (NpcSync::ApplyOwners), deaths returned.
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
				} else if (Protocol::PeekType(packet) == MT::kActorOwners) {
					const auto batch = Protocol::DecodeOwners(packet);
					REQUIRE(batch);
					for (const auto& entry : *batch) {
						claims.Answered(entry.refId, entry.playerId, id, a_now);
						if (entry.playerId == 0) {
							owners.erase(entry.refId);
						} else {
							owners[entry.refId] = entry.playerId;
						}
					}
				}
			}
			return deaths;
		}

		void Offer(std::uint32_t a_ref, Clock::time_point a_now)
		{
			if (const auto reason = claims.Offer(a_ref, OwnerOf(a_ref), id, false, true, a_now)) {
				f.fake->Deliver(peer, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, *reason } }));
			}
			Pump(a_now);
		}

		// NpcSync's scan of the effect hold: a claim of a held NPC goes as OnLocalInteraction's does.
		void JudgeHeld(std::uint32_t a_ref, const Facts& a_facts, Clock::time_point a_now)
		{
			if (effects.Judge(a_ref, a_facts, a_now).claim) {
				claims.Claimed(a_ref, Reason::kInteract, a_now);
				f.fake->Deliver(peer, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, Reason::kInteract } }));
			}
			Pump(a_now);
		}

		void Dies(std::uint32_t a_ref)
		{
			f.fake->Deliver(peer, Protocol::Encode(Protocol::ActorDeath{ .refId = a_ref, .killed = false, .x = 100.0f }, MT::kReportDeath));
		}
	};
}

TEST("effect hold: the friend hacks a robot the host's game runs to self-destruct: their game takes it over and it dies in both")
{
	Fixture    f{ Options(0ms) };
	Game       host{ f, 1, "Host", HOST_IDENTITY };
	Game       bob{ f, 2, "Bob" };
	const auto t0 = Clock::now();
	host.Offer(PROTECTRON, t0);
	bob.Pump(t0);
	REQUIRE(bob.OwnerOf(PROTECTRON) == host.id);

	bob.effects.Touched(PROTECTRON, t0);  // Robotics Expert's Hack
	bob.JudgeHeld(PROTECTRON, HERE, t0);
	host.Pump(t0);
	CHECK(bob.OwnerOf(PROTECTRON) == bob.id);
	CHECK(host.OwnerOf(PROTECTRON) == bob.id);

	for (auto now = t0; now <= t0 + 20s; now += 250ms) {
		bob.effects.Stopped(now);  // the terminal on the Pip-Boy: every frame our game is stopped
	}
	CHECK(bob.effects.EffectBegan(PROTECTRON, MELTDOWN_CLOAK, Caster::kItself, t0 + 21s));
	bob.JudgeHeld(PROTECTRON, With(true), t0 + 30s);
	bob.Dies(PROTECTRON);
	const auto deaths = host.Pump(t0 + 31s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == PROTECTRON);
	CHECK(deaths[0].playerId == bob.id);
}

TEST("effect hold: a robot the server won't hand over yet still dies in both games, as the hold's claims say who fights it")
{
	// The takeover refused (the robot changed hands moments ago; a spawn is never handed over): the claim still tells
	// the server the friend fights it, so their game's report of its death is believed. Without the hold's claims the
	// death came after the 10 s the server gives a fight and was dropped (the player's report: it died in one game).
	Fixture    f{ Options(1h) };
	Game       host{ f, 1, "Host", HOST_IDENTITY };
	Game       bob{ f, 2, "Bob" };
	const auto t0 = Clock::now();
	host.Offer(PROTECTRON, t0);
	host.Offer(RAIDER, t0);
	bob.Pump(t0);

	bob.effects.Touched(PROTECTRON, t0);
	bob.JudgeHeld(PROTECTRON, HERE, t0);
	CHECK(bob.OwnerOf(PROTECTRON) == host.id);  // refused
	bob.Dies(PROTECTRON);
	auto deaths = host.Pump(t0 + 1s);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == PROTECTRON);

	// A robot the friend's game never claimed (the old way, once the activation's claim was over): its death is dropped.
	bob.Dies(RAIDER);
	deaths = host.Pump(t0 + 1s);
	CHECK(deaths.empty());
	CHECK(host.OwnerOf(RAIDER) == host.id);
}
