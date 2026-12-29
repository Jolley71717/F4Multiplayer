// The session server's shared world: deaths, containers, pickups, doors, quests, NPC ownership,
// hits and the relays (shots, lines, voice, markers, pings).

#include "ServerFixture.h"
#include "SessionFile.h"
#include "TakeoverWord.h"
#include "WorkshopPace.h"

#include "game/DeathReports.h"
#include "game/RemoteEdits.h"

#include <cstdlib>
#include <filesystem>
#include <format>
#include <set>
#include <thread>
#include <type_traits>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using Packets = std::vector<std::vector<std::uint8_t>>;
	using Reason = Protocol::ClaimReason;

	// References from plugin files (shareable) and one created at runtime (not).
	constexpr std::uint32_t NPC = 0x0001F001;
	constexpr std::uint32_t NPC2 = 0x0001F002;
	constexpr std::uint32_t NPC3 = 0x0001F003;
	constexpr std::uint32_t CHEST = 0x0002C001;
	constexpr std::uint32_t DOOR = 0x0003D001;
	constexpr std::uint32_t ITEM = 0x0004A001;
	constexpr std::uint32_t QUEST = 0x0005B001;
	constexpr std::uint32_t QUEST2 = 0x0005B002;
	constexpr std::uint32_t RUNTIME = 0xFF001234;

	// All ownership changes in the packets, in order.
	std::vector<Protocol::ActorOwner> Owners(const Packets& a_packets)
	{
		std::vector<Protocol::ActorOwner> out;
		for (const auto& batch : Decoded(a_packets, MT::kActorOwners, [](auto a_data) { return Protocol::DecodeOwners(a_data); })) {
			out.insert(out.end(), batch.begin(), batch.end());
		}
		return out;
	}

	bool HasOwner(const std::vector<Protocol::ActorOwner>& a_owners, std::uint32_t a_ref, std::uint32_t a_player)
	{
		return std::ranges::any_of(a_owners, [&](const auto& a_owner) { return a_owner.refId == a_ref && a_owner.playerId == a_player; });
	}

	// --- what clients send ---

	auto Death(std::uint32_t a_ref, bool a_killed = true)
	{
		return Protocol::Encode(Protocol::ActorDeath{ a_ref, 999, a_killed }, MT::kReportDeath);
	}

	// Where the player says they are (outdoors in the Commonwealth unless a_cell names an interior).
	std::vector<std::uint8_t> StateAt(std::uint32_t a_sequence, float a_x, float a_y, float a_z = 0.0f, std::uint32_t a_cell = 0)
	{
		Protocol::PlayerState state;
		state.sequence = a_sequence;
		state.cell = a_cell;
		state.worldspace = a_cell ? 0 : 0x0000003C;
		state.x = a_x, state.y = a_y, state.z = a_z;
		return Protocol::Encode(state);
	}

	// Each of a_peers' players stands at the Commonwealth's origin (their first state, sequence 1): a game in the world
	// says where it is before it hits, kills or helps anyone up, and the server judges those by it.
	void Together(Fixture& a_f, std::initializer_list<PeerId> a_peers)
	{
		for (const auto peer : a_peers) {
			a_f.fake->Deliver(peer, StateAt(1, 0.0f, 0.0f));
		}
	}

	// A death seen happening: the corpse lies at (a_x, 0, 0) in the reporter's game.
	auto DeathAt(std::uint32_t a_ref, bool a_killed, float a_x)
	{
		return Protocol::Encode(Protocol::ActorDeath{ a_ref, 999, a_killed, a_x, 0.0f, 0.0f }, MT::kReportDeath);
	}

	// The death of an NPC the reporter's game runs that a friend's blow dealt there (a_killer: that friend), the corpse at
	// (a_x, 0, 0): reported as the fall begins, not as the reporter's own kill.
	auto FriendsKillAt(std::uint32_t a_ref, std::uint32_t a_killer, float a_x)
	{
		return Protocol::Encode(Protocol::ActorDeath{ .refId = a_ref, .playerId = 999, .x = a_x, .killerId = a_killer }, MT::kReportDeath);
	}

	// Found already dead in the reporter's save, not seen dying (the host's game sends these: WorldSync's
	// CheckFoundDead).
	auto FoundDeadReport(std::uint32_t a_ref)
	{
		return Protocol::Encode(Protocol::ActorDeath{ .refId = a_ref, .playerId = 999, .foundDead = true }, MT::kReportDeath);
	}

	// a_maximum: the health maximum the sender's game has for the NPC, in points (0: it says none).
	auto Health(std::uint32_t a_ref, float a_health, float a_maximum = 0.0f)
	{
		return Protocol::Encode(Protocol::ActorHealth{ a_ref, a_health, 0, 0, a_maximum }, MT::kReportHealth);
	}

	// What the sender's hit took off its copy of an NPC another game runs, for that game to deal (kReportDamage).
	auto Damage(std::uint32_t a_ref, float a_damage)
	{
		return Protocol::Encode(Protocol::ActorHealth{ a_ref, a_damage }, MT::kReportDamage);
	}

	auto Container(std::uint32_t a_container, std::uint32_t a_item, std::int32_t a_count)
	{
		return Protocol::Encode(Protocol::ContainerChange{ a_container, a_item, a_count }, MT::kReportContainer);
	}

	auto Pickup(std::uint32_t a_ref)
	{
		return Protocol::Encode(Protocol::RefPickedUp{ a_ref }, MT::kReportPickup);
	}

	auto Door(std::uint32_t a_ref, std::uint8_t a_open, std::uint8_t a_locked)
	{
		return Protocol::Encode(Protocol::RefState{ a_ref, a_open, a_locked }, MT::kReportRefState);
	}

	auto Claim(std::vector<Protocol::ActorClaim> a_claims)
	{
		return Protocol::Encode(a_claims);
	}

	auto Claim(std::uint32_t a_ref, Reason a_reason = Reason::kUnowned)
	{
		return Claim(std::vector<Protocol::ActorClaim>{ { a_ref, a_reason } });
	}

	auto Release(std::uint32_t a_ref)
	{
		return Protocol::EncodeRelease(std::vector<std::uint32_t>{ a_ref });
	}

	auto Positions(std::vector<std::uint32_t> a_refs)
	{
		std::vector<Protocol::ActorState> states;
		for (const auto ref : a_refs) {
			Protocol::ActorState state;
			state.refId = ref;
			state.x = 1.0f;
			states.push_back(state);
		}
		return Protocol::Encode(states, MT::kActorStates);
	}

	// The sender's state of an NPC it runs, saying whether it is down there (Protocol::ActorLife).
	auto LifeState(std::uint32_t a_ref, bool a_down)
	{
		Protocol::ActorState state;
		state.refId = a_ref;
		state.x = 1.0f;
		state.life = a_down ? Protocol::ActorLife::kDown : Protocol::ActorLife::kUp;
		return Protocol::Encode(std::vector<Protocol::ActorState>{ state }, MT::kActorStates);
	}

	auto Hit(std::uint32_t a_victim, float a_damage, bool a_byPlayer, std::uint32_t a_attacker)
	{
		return Protocol::Encode(Protocol::PlayerHit{ a_victim, a_damage, a_byPlayer, a_attacker }, MT::kPlayerHit);
	}

	auto Stage(std::uint32_t a_quest, std::uint16_t a_stage)
	{
		return Protocol::Encode(Protocol::QuestStage{ a_quest, a_stage }, MT::kReportQuestStage);
	}

	auto Markers(std::vector<Protocol::MapMarker> a_markers)
	{
		return Protocol::Encode(Protocol::MarkersFound{ 999, std::move(a_markers) }, MT::kReportMarkers);
	}

	// a_count markers discovered (flags 3) from a_first on, in one report.
	auto MarkerRun(std::uint32_t a_first, std::size_t a_count)
	{
		std::vector<Protocol::MapMarker> markers;
		for (std::size_t i = 0; i < a_count; ++i) {
			markers.push_back({ a_first + static_cast<std::uint32_t>(i), 3 });
		}
		return Markers(std::move(markers));
	}

	// How many markers the packets pass on, all batches together.
	std::size_t MarkersIn(const Packets& a_packets)
	{
		std::size_t count = 0;
		for (const auto& found : Decoded(a_packets, MT::kMarkersFound, Protocol::DecodeMarkers)) {
			count += found.markers.size();
		}
		return count;
	}

	// Sends a_packets as fast as possible, then waits until a_watcher has been sent a_count
	// packets of a_type, emptying every peer's queue along the way (big bursts would make WaitFor
	// slow). Returns what a_watcher got.
	Packets Burst(Fixture& a_f, const std::vector<std::pair<PeerId, std::vector<std::uint8_t>>>& a_packets, std::initializer_list<PeerId> a_peers,
		PeerId a_watcher, MT a_type, std::size_t a_count)
	{
		for (const auto& [peer, packet] : a_packets) {
			a_f.fake->Deliver(peer, packet);
		}
		Packets watched;
		const auto deadline = std::chrono::steady_clock::now() + 60s;
		while (Count(watched, a_type) < a_count && std::chrono::steady_clock::now() < deadline) {
			std::this_thread::sleep_for(50ms);
			for (const auto peer : a_peers) {
				auto got = a_f.fake->Take(peer);
				if (peer == a_watcher) {
					std::ranges::move(got, std::back_inserter(watched));
				}
			}
		}
		return watched;
	}
}

// ---- deaths and health ------------------------------------------------------------------

TEST("server world: a death is relayed to the others with the reporter's player ID")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Death(NPC, true));  // claims to be player 999
	const auto deaths = Decoded(Received(f, 2), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == NPC);
	CHECK(deaths[0].playerId == alice);
	CHECK(deaths[0].killed);
	CHECK(Count(Received(f, 1), MT::kActorDied) == 0);
}

TEST("server world: the same death isn't relayed twice")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Death(NPC));
	Clear(f, { 1, 2 });

	f.fake->Deliver(2, Death(NPC));
	f.fake->Deliver(1, Death(NPC));
	CHECK(Count(Received(f, 1), MT::kActorDied) == 0);
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);
}

TEST("server world: deaths of the player or runtime references aren't shared")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Death(0));
	f.fake->Deliver(1, Death(Protocol::PLAYER_REF_ID));
	f.fake->Deliver(1, Death(RUNTIME));
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);

	JoinAs(f, 3, "Carol");
	const auto world = WorldStates(Received(f, 3));
	REQUIRE(world.size() == 1);
	CHECK(world[0].deadActors.empty());
}

TEST("server world: a late joiner gets the dead actors")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	f.fake->Deliver(1, Death(NPC));
	f.fake->Deliver(1, Death(NPC2, false));

	JoinAs(f, 2, "Bob");
	const auto world = WorldStates(Received(f, 2));
	REQUIRE(world.size() == 1);
	CHECK((std::set<std::uint32_t>(world[0].deadActors.begin(), world[0].deadActors.end()) == std::set<std::uint32_t>{ NPC, NPC2 }));
}

TEST("server world: a death frees the NPC's owner, and the dead can't be claimed")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, alice));
	Clear(f, { 1 });

	f.fake->Deliver(1, Death(NPC));  // its runner reports it (a report from anyone else is dropped)
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, 0));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, 0));

	f.fake->Deliver(2, Claim(NPC, Reason::kCompanion));
	CHECK(Owners(Received(f, 2)).empty());
	CHECK(Owners(Received(f, 1)).empty());

	JoinAs(f, 3, "Carol");
	CHECK(Owners(Received(f, 3)).empty());
}

TEST("server world: health is relayed to the others, but not for the dead")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Health(NPC, 0.5f));
	const auto health = Decoded(Received(f, 2), MT::kActorHealth, Protocol::DecodeActorHealth);
	REQUIRE(health.size() == 1);
	CHECK(health[0].refId == NPC);
	CHECK(health[0].health == 0.5f);
	CHECK(Count(Received(f, 1), MT::kActorHealth) == 0);

	f.fake->Deliver(1, Death(NPC));
	f.fake->Deliver(1, Health(NPC, 0.0f));
	f.fake->Deliver(1, Health(RUNTIME, 0.2f));
	CHECK(Count(Received(f, 2), MT::kActorHealth) == 0);
}

TEST("server world: a report about a dead NPC is dropped with a log line, and the sender's game is told the death again")
{
	Server::Options options;
	options.aliveAgainGrace = std::chrono::seconds{ 300 };  // the wait before the first reminder: long, crossed with Fixture::Advance
	options.remindDeadEvery = std::chrono::seconds{ 150 };
	Fixture    f{ options };
	const auto bob = JoinAs(f, 1, "Bob");
	const auto alice = JoinAs(f, 2, "Alice");
	// Bob has been here longest, so on this dedicated server his game stands in for the host's (Server::hostPlayer):
	// Alice's game is told the death only once his is in reach of the NPC for the grace.
	f.fake->Deliver(1, StateAt(1, 50.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(1, DeathAt(NPC, true, 1.0f));  // Bob's kill: the corpse lies at (1, 0, 0) for him
	f.Advance(std::chrono::seconds{ 310 });  // past Bob's own grace since he asked for the world
	Clear(f, { 1, 2 });

	// Alice's game has it alive (her cell reset, or her save is older): her hit on it goes nowhere, nor do her damage
	// report and her claims. Her game isn't told the death again at once: a host's game walking in beside hers would
	// offer the NPC in the same moment, and bring it back for everyone.
	// (The server answers at most 10 heartbeats a second, and each Received sends one: sparingly below.)
	f.fake->Deliver(2, Health(NPC, 0.5f));
	f.fake->Deliver(2, Protocol::Encode(Protocol::ActorHealth{ NPC, 0.2f }, MT::kReportDamage));
	f.fake->Deliver(2, Claim(NPC));
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);
	CHECK(f.Logged(std::format("health of {:08X} from player {} dropped: the session has it dead", NPC, alice)));
	const auto toBob = Received(f, 1);
	CHECK(Count(toBob, MT::kActorHealth) == 0);
	CHECK(Count(toBob, MT::kActorDamaged) == 0);
	// Once her game has reported about it for aliveAgainGrace with the NPC still dead, it is told, with where the NPC
	// fell, as the world state would say.
	f.Advance(std::chrono::seconds{ 200 });
	Clear(f, { 1 });  // Bob's game is still there (a silent one is dropped)
	f.fake->Deliver(2, Health(NPC, 0.4f));  // 200 s in: still nothing
	f.fake->Settle();
	f.Advance(std::chrono::seconds{ 200 });
	Clear(f, { 1 });
	f.fake->Deliver(2, Hit(bob, 10.0f, false, NPC));  // 400 s in; its copy there still fights Bob's stand-in
	const auto deaths = Decoded(Received(f, 2), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == NPC);
	CHECK(deaths[0].playerId == 0);
	CHECK(!deaths[0].killed);
	CHECK(deaths[0].x == 1.0f);
	CHECK(f.Logged(std::format("a hit by {:08X} from player {} dropped: the session has it dead", NPC, alice)));
	CHECK(Count(Received(f, 1), MT::kPlayerDamaged) == 0);
	// Not again so soon, then once per remindDeadEvery while her game keeps reporting about it.
	f.fake->Deliver(2, Protocol::Encode(Protocol::ActorHealth{ NPC, 0.2f }, MT::kReportDamage));
	f.fake->Settle();
	f.Advance(std::chrono::seconds{ 200 });
	Clear(f, { 1 });
	f.fake->Deliver(2, Claim(NPC));
	CHECK(Count(Received(f, 2), MT::kActorDied) == 1);
}

TEST("server world: a hit by an NPC the reporter's game can't name reaches its victim with no attacker")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	Together(f, { 1, 2 });
	Clear(f, { 1, 2 });

	// An NPC of a plugin the session's table lacks hit Bob's stand-in in Alice's game: her game can't name it on the
	// wire (FormTranslate), and Bob's game judges the hit by her distance (PlayerHits).
	f.fake->Deliver(1, Hit(bob, 9.0f, false, 0));
	const auto damage = Decoded(Received(f, 2), MT::kPlayerDamaged, Protocol::DecodePlayerHit);
	REQUIRE(damage.size() == 1);
	CHECK(damage[0].playerId == alice);
	CHECK(damage[0].damage == 9.0f);
	CHECK(!damage[0].byPlayer);
	CHECK(damage[0].attacker == 0u);
}

namespace
{
	auto CopyDamage(std::uint32_t a_ref, float a_fraction, std::uint32_t a_seq = 0)
	{
		return Protocol::Encode(Protocol::ActorHealth{ a_ref, a_fraction, a_seq }, MT::kReportDamage);
	}

	auto Answer(std::uint32_t a_ref, std::uint32_t a_seq, std::uint32_t a_hitter, Protocol::DamageAnswer::Why a_why, float a_fraction)
	{
		return Protocol::Encode(Protocol::DamageAnswer{ a_ref, a_seq, a_hitter, a_why, a_fraction }, MT::kReportDamageAnswer);
	}

	std::vector<Protocol::DamageAnswer> Answers(const Packets& a_packets)
	{
		return Decoded(a_packets, MT::kDamageAnswer, [](auto a_data) { return Protocol::DecodeDamageAnswer(a_data); });
	}

	std::vector<Protocol::ActorHealth> Damaged(const Packets& a_packets)
	{
		return Decoded(a_packets, MT::kActorDamaged, Protocol::DecodeActorHealth);
	}
}

TEST("server world: damage a player took off their copy of an NPC goes to the game that runs it alone, named as theirs, and never none, more than all of it, or on a runtime reference")
{
	using Why = Protocol::DamageAnswer::Why;
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2, 3 });

	// Up to 0.10.0 it went to everyone but the sender, each game judging by its own table: with two tables a round trip
	// behind, every game dropped it, and the hitter's copy was healed by the runner's next report.
	f.fake->Deliver(2, CopyDamage(NPC, 0.25f, 7));
	const auto damage = Damaged(Received(f, 1));
	REQUIRE(damage.size() == 1);
	CHECK(damage[0].refId == NPC);
	CHECK(damage[0].health == 0.25f);
	CHECK(damage[0].seq == 7);
	CHECK(damage[0].playerId == bob);
	CHECK(Count(Received(f, 3), MT::kActorDamaged) == 0);
	CHECK(Count(Received(f, 2), MT::kActorDamaged) == 0);
	CHECK(Answers(Received(f, 2)).empty());  // nothing to answer yet: the runner will

	// None of these is sent on; each numbered one is still answered, so the hitter's copy doesn't wait 30 s on it.
	for (const float bad : { 0.0f, -0.5f, 1.5f }) {
		f.fake->Deliver(2, CopyDamage(NPC, bad, 8));
	}
	f.fake->Deliver(2, CopyDamage(RUNTIME, 0.2f, 9));  // a spawn the session no longer has
	CHECK(Count(Received(f, 1), MT::kActorDamaged) == 0);
	const auto refusals = Answers(Received(f, 2));
	REQUIRE(refusals.size() == 4);
	for (std::size_t i = 0; i < 3; ++i) {
		CHECK(refusals[i].seq == 8);
		CHECK(refusals[i].why == Why::kNoHealthThere);
	}
	CHECK(refusals[3].seq == 9);
	CHECK(refusals[3].why == Why::kNobodyRuns);

	// The runner's answer goes to the player whose hit it was, as that runner's; one it addresses to itself, or to
	// nobody, goes nowhere.
	f.fake->Deliver(1, Answer(NPC, 7, bob, Why::kApplied, 0.25f));
	f.fake->Deliver(1, Answer(NPC, 7, alice, Why::kApplied, 0.25f));
	f.fake->Deliver(1, Answer(NPC, 7, 0, Why::kApplied, 0.25f));
	const auto answers = Answers(Received(f, 2));
	REQUIRE(answers.size() == 1);
	CHECK(answers[0].refId == NPC);
	CHECK(answers[0].seq == 7);
	CHECK(answers[0].playerId == alice);
	CHECK(answers[0].why == Why::kApplied);
	CHECK(answers[0].health == 0.25f);
	CHECK(Answers(Received(f, 1)).empty());
	CHECK(Answers(Received(f, 3)).empty());
	f.fake->Deliver(2, CopyDamage(NPC, 0.1f, 10));
	REQUIRE(Damaged(Received(f, 1)).size() == 1);
	f.fake->Deliver(1, Answer(NPC, 10, bob, Why::kDeadThere, 0.1f));
	const auto refused = Answers(Received(f, 2));
	REQUIRE(refused.size() == 1);
	CHECK(refused[0].why == Why::kDeadThere);
	CHECK(refused[0].playerId == alice);
	// Carol neither runs the NPC nor ran it lately: her answer to Bob's hit goes nowhere (it would refund his copy a hit
	// Alice took off).
	f.fake->Deliver(3, Answer(NPC, 11, bob, Why::kDeadThere, 0.1f));
	CHECK(Answers(Received(f, 2)).empty());
	// Alice, on record, says "not mine": passed through as it is, whatever she echoed of the damage.
	f.fake->Deliver(2, CopyDamage(NPC, 0.2f, 12));
	REQUIRE(Damaged(Received(f, 1)).size() == 1);
	f.fake->Deliver(1, Answer(NPC, 12, bob, Why::kNotTheRunner, 0.0f));
	const auto unsent = Answers(Received(f, 2));
	REQUIRE(unsent.size() == 1);
	CHECK(unsent[0].why == Why::kNotTheRunner);
	CHECK(unsent[0].seq == 12);
}

TEST("server world: numbered damage nobody can take is refused to its sender with the reason: nobody runs it, the sender runs it, the session has it dead, over budget")
{
	using Why = Protocol::DamageAnswer::Why;
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2 });

	// Nobody runs NPC2 (the hit's claim, ahead of the damage, was not granted): the sender is told, and gives its copy the
	// health back. Unnumbered damage (an older sim, the bot) is dropped without a word, as before.
	f.fake->Deliver(2, CopyDamage(NPC2, 0.3f, 1));
	auto answers = Answers(Received(f, 2));
	REQUIRE(answers.size() == 1);
	CHECK(answers[0].refId == NPC2);
	CHECK(answers[0].seq == 1);
	CHECK(answers[0].playerId == 0);  // the server's own answer
	CHECK(answers[0].why == Why::kNobodyRuns);
	CHECK(answers[0].health == 0.3f);
	CHECK(Count(Received(f, 1), MT::kActorDamaged) == 0);
	f.fake->Deliver(2, CopyDamage(NPC2, 0.3f, 0));
	CHECK(Answers(Received(f, 2)).empty());
	CHECK(f.Logged(std::format("damage on {:08X} from player {} refused: nobody runs it", NPC2, 2)));

	// The sender runs it (its hit's claim took it over): the drop on what was its copy is the truth now, nothing to send on.
	f.fake->Deliver(1, CopyDamage(NPC, 0.2f, 2));
	answers = Answers(Received(f, 1));
	REQUIRE(answers.size() == 1);
	CHECK(answers[0].why == Why::kYouRunIt);
	CHECK(answers[0].seq == 2);
	CHECK(Count(Received(f, 2), MT::kActorDamaged) == 0);

	// Dead for the session: refused, and the sender's game is told the death again as before.
	f.fake->Deliver(1, Death(NPC));
	Clear(f, { 1, 2 });
	f.fake->Deliver(2, CopyDamage(NPC, 0.2f, 3));
	answers = Answers(Received(f, 2));
	REQUIRE(answers.size() == 1);
	CHECK(answers[0].why == Why::kDeadInSession);
	CHECK(answers[0].seq == 3);
	CHECK(f.Logged(std::format("damage of {:08X} from player {} dropped: the session has it dead", NPC, 2)));

	// Over the sender's event budget: still answered (a small packet to the sender alone), so the hit is not lost without
	// a word. Alice runs NPC3; Bob's first hundreds reach her, the one past the budget comes back refused.
	f.fake->Deliver(1, Claim(NPC3));
	Clear(f, { 1, 2 });
	f.HoldClock();
	std::size_t reached = 0;
	std::size_t refused = 0;
	for (std::uint32_t i = 0; i < 520; ++i) {
		f.fake->Deliver(2, CopyDamage(NPC3, 0.001f, 100 + i));
	}
	Sync(f, 2);
	reached = Damaged(f.fake->Take(1)).size();
	for (const auto& answer : Answers(f.fake->Take(2))) {
		refused += answer.why == Why::kOverBudget;
	}
	CHECK(reached > 400);
	CHECK(refused > 0);
	CHECK(reached + refused == 520);
	CHECK(f.Logged(std::format("player {} sends too many events", 2)));
	(void)alice;
}

TEST("server world: a game that says it doesn't run the NPC it was sent damage for has it sent on to the runner on record, once; with nobody on record the hitter is told")
{
	using Why = Protocol::DamageAnswer::Why;
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	const auto carol = JoinAs(f, 3, "Carol");
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2, 3 });

	// Bob's damage goes to Alice. Before she applies it, Carol's hit takes the NPC over: Alice's game, told so, answers
	// that she doesn't run it. The server sends the damage on to Carol, as Bob's, and Bob hears nothing of the detour.
	f.fake->Deliver(2, CopyDamage(NPC, 0.25f, 5));
	REQUIRE(Damaged(Received(f, 1)).size() == 1);
	f.Advance(5100ms);  // TAKEOVER_COOLDOWN
	f.fake->Deliver(3, Claim(NPC, Reason::kInteract));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, carol));
	Clear(f, { 2, 3 });
	f.fake->Deliver(1, Answer(NPC, 5, bob, Why::kNotTheRunner, 0.25f));
	const auto rerouted = Damaged(Received(f, 3));
	REQUIRE(rerouted.size() == 1);
	CHECK(rerouted[0].seq == 5);
	CHECK(rerouted[0].playerId == bob);
	CHECK(rerouted[0].health == 0.25f);
	CHECK(Answers(Received(f, 2)).empty());
	// Carol applies it and says so: Bob's copy learns the hit landed, as Carol's answer.
	f.fake->Deliver(3, Answer(NPC, 5, bob, Why::kApplied, 0.25f));
	auto answers = Answers(Received(f, 2));
	REQUIRE(answers.size() == 1);
	CHECK(answers[0].why == Why::kApplied);
	CHECK(answers[0].playerId == carol);

	// Carol lets the NPC go (unloaded) as Bob's next hit is on its way to her: nobody runs it now, and Bob is told so, as
	// Carol's answer, so his copy gets the hit back and his game offers the NPC as any other.
	f.fake->Deliver(2, CopyDamage(NPC, 0.1f, 6));
	REQUIRE(Damaged(Received(f, 3)).size() == 1);
	f.fake->Deliver(3, Protocol::EncodeRelease({ NPC }));
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(3, Answer(NPC, 6, bob, Why::kNotTheRunner, 0.1f));
	answers = Answers(Received(f, 2));
	REQUIRE(answers.size() == 1);
	CHECK(answers[0].why == Why::kNobodyRuns);
	CHECK(answers[0].seq == 6);
	CHECK(answers[0].playerId == carol);
	CHECK(Count(Received(f, 1), MT::kActorDamaged) == 0);

	// Bob's own hit's claim took it over meanwhile, and the game it went to says "not mine": Bob runs it himself now.
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(2, CopyDamage(NPC, 0.1f, 7));
	REQUIRE(Damaged(Received(f, 1)).size() == 1);
	f.Advance(5100ms);
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(1, Answer(NPC, 7, bob, Why::kNotTheRunner, 0.1f));
	answers = Answers(Received(f, 2));
	REQUIRE(answers.size() == 1);
	CHECK(answers[0].why == Why::kYouRunIt);
	CHECK(answers[0].playerId == alice);
	CHECK(f.Logged(std::format("damage on {:08X} from player {} sent on to player {}, who runs it now", NPC, bob, carol)));

	// The runner on record itself says "not mine" (its release is still on its way): the refusal goes through as it is,
	// so the hitter's log says what happened rather than "nobody runs it" while the table still names a runner.
	f.fake->Deliver(2, Protocol::EncodeRelease({ NPC }));
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(2, CopyDamage(NPC, 0.1f, 8));
	REQUIRE(Damaged(Received(f, 1)).size() == 1);
	f.fake->Deliver(1, Answer(NPC, 8, bob, Why::kNotTheRunner, 0.1f));
	answers = Answers(Received(f, 2));
	REQUIRE(answers.size() == 1);
	CHECK(answers[0].why == Why::kNotTheRunner);
	CHECK(answers[0].playerId == alice);
	CHECK(Count(Received(f, 3), MT::kActorDamaged) == 0);

	// Only the game the damage was sent to may answer it, however the table moved since: Carol, who never had hit 9, is
	// not heard; Alice, who had it, is, long after any grace.
	f.fake->Deliver(2, CopyDamage(NPC, 0.1f, 9));
	REQUIRE(Damaged(Received(f, 1)).size() == 1);
	f.fake->Deliver(3, Answer(NPC, 9, bob, Why::kDeadThere, 0.1f));
	CHECK(Answers(Received(f, 2)).empty());
	f.Advance(60s);
	f.fake->Deliver(1, Answer(NPC, 9, bob, Why::kApplied, 0.1f));
	answers = Answers(Received(f, 2));
	REQUIRE(answers.size() == 1);
	CHECK(answers[0].why == Why::kApplied);
	// The same hit answered twice: the second is nothing.
	f.fake->Deliver(1, Answer(NPC, 9, bob, Why::kDeadThere, 0.1f));
	CHECK(Answers(Received(f, 2)).empty());

	// The game a hit went to leaves: the hit is answered for it, "nobody runs it", as that game's, so the hitter's copy
	// gets it back now rather than after its lost timer.
	f.fake->Deliver(2, CopyDamage(NPC, 0.1f, 15));
	REQUIRE(Damaged(Received(f, 1)).size() == 1);
	f.fake->Disconnect(1);
	REQUIRE(f.LoggedSoon(std::format("player {} left", alice)));
	answers = Answers(Received(f, 2));
	REQUIRE(answers.size() == 1);
	CHECK(answers[0].refId == NPC);  // the copy finds the hit by it
	CHECK(answers[0].seq == 15);
	CHECK(answers[0].why == Why::kNobodyRuns);
	CHECK(answers[0].playerId == alice);
	JoinAs(f, 1, "Alice");  // back, with whatever id
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2, 3 });

	// A late refusal of any kind from a game that no longer runs the NPC is judged by who does now, as "not mine" is:
	// Alice's hold ran out after Bob's own claim took the NPC over, so Bob is told he runs it (his copy keeps the drop).
	f.fake->Deliver(2, CopyDamage(NPC, 0.1f, 17));
	REQUIRE(Damaged(Received(f, 1)).size() == 1);
	f.Advance(5100ms);
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(1, Answer(NPC, 17, bob, Why::kHeldTooLong, 0.1f));
	answers = Answers(Received(f, 2));
	REQUIRE(answers.size() == 1);
	CHECK(answers[0].why == Why::kYouRunIt);
	CHECK(answers[0].seq == 17);
	f.fake->Deliver(2, Protocol::EncodeRelease({ NPC }));
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2, 3 });

	// An answer that names another NPC than the hit was on goes nowhere: it would send the hit on under that NPC's id.
	f.fake->Deliver(2, CopyDamage(NPC, 0.1f, 16));
	REQUIRE(Damaged(Received(f, 1)).size() == 1);
	f.fake->Deliver(1, Answer(NPC2, 16, bob, Why::kApplied, 0.1f));
	CHECK(Answers(Received(f, 2)).empty());
	f.fake->Deliver(1, Answer(NPC, 16, bob, Why::kApplied, 0.1f));
	CHECK(Answers(Received(f, 2)).size() == 1);

	// Dead for the session since it was sent on: a "not mine" answer isn't sent on to anyone; the hitter is told the
	// session has it dead, and (a joiner) reminded of the death as for any report about the dead.
	f.fake->Deliver(2, CopyDamage(NPC, 0.1f, 10));
	REQUIRE(Damaged(Received(f, 1)).size() == 1);
	f.fake->Deliver(1, Death(NPC));
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(3, Claim(NPC));  // Carol has it alive from an older save: refused, the dead can't be claimed
	f.fake->Deliver(1, Answer(NPC, 10, bob, Why::kNotTheRunner, 0.1f));
	answers = Answers(Received(f, 2));
	REQUIRE(answers.size() == 1);
	CHECK(answers[0].why == Why::kDeadInSession);
	CHECK(answers[0].seq == 10);
	CHECK(Count(Received(f, 3), MT::kActorDamaged) == 0);
}

// ---- containers -------------------------------------------------------------------------

TEST("server world: container changes are numbered and echoed to everyone with the sender's ID")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Container(CHEST, ITEM, -3));
	f.fake->Deliver(1, Container(CHEST, ITEM + 1, 2));
	f.fake->Deliver(2, Container(CHEST, ITEM, 1));

	for (const PeerId peer : { 1, 2 }) {
		const auto changes = Decoded(Received(f, peer), MT::kContainerChanged, Protocol::DecodeIndexedContainerChange);
		REQUIRE(changes.size() == 3);
		for (std::uint32_t i = 0; i < 3; ++i) {
			CHECK(changes[i].index == i);
			CHECK(changes[i].change.container == CHEST);
		}
		CHECK(changes[0].playerId == alice);
		CHECK(changes[0].change.item == ITEM);
		CHECK(changes[0].change.count == -3);
		CHECK(changes[1].playerId == alice);
		CHECK(changes[1].change.count == 2);
		CHECK(changes[2].playerId == bob);
	}
}

TEST("server world: invalid container changes are dropped and don't take a number")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	Clear(f, { 1 });

	f.fake->Deliver(1, Container(CHEST, ITEM, 0));
	f.fake->Deliver(1, Container(CHEST, 0, 1));
	f.fake->Deliver(1, Container(RUNTIME, ITEM, 1));
	f.fake->Deliver(1, Container(0, ITEM, 1));
	f.fake->Deliver(1, Container(CHEST, ITEM, Protocol::MAX_ITEM_COUNT + 1));
	f.fake->Deliver(1, Container(CHEST, ITEM, -Protocol::MAX_ITEM_COUNT - 1));
	f.fake->Deliver(1, Container(CHEST, ITEM, Protocol::MAX_ITEM_COUNT));

	const auto changes = Decoded(Received(f, 1), MT::kContainerChanged, Protocol::DecodeIndexedContainerChange);
	REQUIRE(changes.size() == 1);
	CHECK(changes[0].index == 0);
	CHECK(changes[0].change.count == Protocol::MAX_ITEM_COUNT);
}

TEST("server world: a late joiner gets the container changes")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Container(CHEST, ITEM, -1));
	f.fake->Deliver(2, Container(CHEST, ITEM, 5));

	JoinAs(f, 3, "Carol");
	const auto world = WorldStates(Received(f, 3));
	REQUIRE(world.size() == 1);
	CHECK(world[0].containerFirstIndex == 0);
	REQUIRE(world[0].containerChanges.size() == 2);
	CHECK(world[0].containerChanges[0].index == 0);
	CHECK(world[0].containerChanges[0].playerId == alice);
	CHECK(world[0].containerChanges[0].change.count == -1);
	CHECK(world[0].containerChanges[1].index == 1);
	CHECK(world[0].containerChanges[1].playerId == bob);
	CHECK(world[0].containerChanges[1].change.count == 5);
}

TEST("server world: a world from this session only gets the container changes it lacks")
{
	Fixture    f;
	const auto welcome = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(welcome);
	for (int i = 0; i < 5; ++i) {
		f.fake->Deliver(1, Container(CHEST, ITEM + i, 1));
	}

	auto hello = Fixture::MakeHello("Bob");
	hello.world = { welcome->sessionId, 3 };
	REQUIRE(f.Join(2, hello));
	auto world = WorldStates(Received(f, 2));
	REQUIRE(world.size() == 1);
	CHECK(world[0].containerFirstIndex == 3);
	REQUIRE(world[0].containerChanges.size() == 2);
	CHECK(world[0].containerChanges[0].index == 3);
	CHECK(world[0].containerChanges[0].change.item == ITEM + 3);
	CHECK(world[0].containerChanges[1].index == 4);
	CHECK(world[0].containerChanges[1].change.item == ITEM + 4);

	// Past the end (it can't know more than the server, but mustn't break it).
	hello = Fixture::MakeHello("Carol");
	hello.world = { welcome->sessionId, 100 };
	REQUIRE(f.Join(3, hello));
	world = WorldStates(Received(f, 3));
	REQUIRE(world.size() == 1);
	CHECK(world[0].containerFirstIndex == 5);
	CHECK(world[0].containerChanges.empty());
}

TEST("server world: a world from another session gets every container change")
{
	Fixture    f;
	const auto welcome = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(welcome);
	for (int i = 0; i < 5; ++i) {
		f.fake->Deliver(1, Container(CHEST, ITEM + i, 1));
	}

	auto hello = Fixture::MakeHello("Bob");
	hello.world = { welcome->sessionId + 1, 3 };
	REQUIRE(f.Join(2, hello));
	const auto world = WorldStates(Received(f, 2));
	REQUIRE(world.size() == 1);
	CHECK(world[0].containerFirstIndex == 0);
	REQUIRE(world[0].containerChanges.size() == 5);
	CHECK(world[0].containerChanges[0].change.item == ITEM);
}

TEST("server world: a world request after loading a save follows the same rule")
{
	Fixture    f;
	const auto welcome = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(welcome);
	for (int i = 0; i < 5; ++i) {
		f.fake->Deliver(1, Container(CHEST, ITEM + i, 1));
	}
	f.fake->Deliver(1, Death(NPC));
	Clear(f, { 1 });

	f.fake->Deliver(1, Protocol::Encode(Protocol::WorldRequest{ welcome->sessionId, 4 }));
	auto world = WorldStates(Received(f, 1));
	REQUIRE(world.size() == 1);
	CHECK(world[0].containerFirstIndex == 4);
	REQUIRE(world[0].containerChanges.size() == 1);
	CHECK(world[0].containerChanges[0].change.item == ITEM + 4);
	CHECK(world[0].deadActors == std::vector<std::uint32_t>{ NPC });

	f.fake->Deliver(1, Protocol::Encode(Protocol::WorldRequest{ 12345, 4 }));
	world = WorldStates(Received(f, 1));
	REQUIRE(world.size() == 1);
	CHECK(world[0].containerFirstIndex == 0);
	CHECK(world[0].containerChanges.size() == 5);
}

TEST("server world: a world request past the end of the log answers with containerFirstIndex = log size and no changes")
{
	// A save from before the host's game stopped without writing its last changes asks from further on
	// than the server knows: the answer says where the log ends, which is how the client knows to count
	// from there (ContainerLedger::Ledger::OnChunk). The rest of the world comes as usual.
	Fixture    f;
	const auto welcome = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(welcome);
	for (int i = 0; i < 3; ++i) {
		f.fake->Deliver(1, Container(CHEST, ITEM + i, 1));
	}
	f.fake->Deliver(1, Death(NPC));
	Clear(f, { 1 });

	f.fake->Deliver(1, Protocol::Encode(Protocol::WorldRequest{ welcome->sessionId, 45 }));
	const auto world = WorldStates(Received(f, 1));
	REQUIRE(world.size() == 1);
	CHECK(world[0].containerFirstIndex == 3);
	CHECK(world[0].containerChanges.empty());
	CHECK(world[0].deadActors == std::vector<std::uint32_t>{ NPC });

	// The next change takes the first number past the end, which is where the client now counts from.
	f.fake->Deliver(1, Container(CHEST, ITEM, -1));
	const auto changes = Decoded(Received(f, 1), MT::kContainerChanged, Protocol::DecodeIndexedContainerChange);
	REQUIRE(changes.size() == 1);
	CHECK(changes[0].index == 3);
}

TEST("server world: a big world state is sent in chunks")
{
	// 4500 changes: more than one chunk. A player may report 500 events a second, so nine share it.
	constexpr std::size_t PLAYERS = 9;
	constexpr std::size_t TOTAL = Protocol::WORLD_STATE_CHUNK + 500;
	static_assert(TOTAL / PLAYERS <= 500);

	Server::Options options;
	options.maxPlayers = PLAYERS + 1;
	Fixture       f{ options };
	std::uint64_t session = 0;
	for (PeerId peer = 1; peer <= PLAYERS; ++peer) {
		const auto welcome = f.Join(peer, Fixture::MakeHello(std::format("P{}", peer)));
		REQUIRE(welcome);
		session = welcome->sessionId;
	}
	std::vector<std::pair<PeerId, std::vector<std::uint8_t>>> packets;
	for (std::size_t i = 0; i < TOTAL; ++i) {
		packets.emplace_back(static_cast<PeerId>(1 + i % PLAYERS), Container(CHEST, static_cast<std::uint32_t>(ITEM + i), 1));
	}
	const auto watched = Burst(f, packets, { 1, 2, 3, 4, 5, 6, 7, 8, 9 }, 1, MT::kContainerChanged, TOTAL);
	REQUIRE(Count(watched, MT::kContainerChanged) == TOTAL);

	// Every list is chunked alike; check the container changes line up across chunks.
	const auto check = [&](const std::vector<Protocol::WorldState>& a_world, std::size_t a_from) {
		REQUIRE(a_world.size() == 2);
		CHECK(a_world[0].containerFirstIndex == a_from);
		CHECK(a_world[0].containerChanges.size() == Protocol::WORLD_STATE_CHUNK);
		CHECK(a_world[1].containerFirstIndex == a_from + Protocol::WORLD_STATE_CHUNK);
		CHECK(a_world[1].containerChanges.size() == TOTAL - a_from - Protocol::WORLD_STATE_CHUNK);
		for (const auto& chunk : a_world) {
			for (const auto& change : chunk.containerChanges) {
				if (change.change.item != ITEM + change.index) {
					CHECK(change.change.item == ITEM + change.index);
					return;
				}
			}
		}
	};

	REQUIRE(f.Join(10, Fixture::MakeHello("Late")));
	check(WorldStates(Received(f, 10)), 0);

	f.fake->Deliver(10, Protocol::Encode(Protocol::WorldRequest{ session, 300 }));
	check(WorldStates(Received(f, 10)), 300);

	// From well into the list it fits one chunk again.
	f.fake->Deliver(10, Protocol::Encode(Protocol::WorldRequest{ session, 1000 }));
	const auto one = WorldStates(Received(f, 10));
	REQUIRE(one.size() == 1);
	CHECK(one[0].containerFirstIndex == 1000);
	CHECK(one[0].containerChanges.size() == TOTAL - 1000);
}

// ---- pickups and doors ------------------------------------------------------------------

TEST("server world: a pickup is relayed once and late joiners get it")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Pickup(ITEM));
	const auto pickups = Decoded(Received(f, 2), MT::kRefPickedUp, Protocol::DecodeRefPickedUp);
	REQUIRE(pickups.size() == 1);
	CHECK(pickups[0].refId == ITEM);
	CHECK(Count(Received(f, 1), MT::kRefPickedUp) == 0);

	f.fake->Deliver(2, Pickup(ITEM));
	f.fake->Deliver(1, Pickup(RUNTIME));
	CHECK(Count(Received(f, 1), MT::kRefPickedUp) == 0);
	CHECK(Count(Received(f, 2), MT::kRefPickedUp) == 0);

	JoinAs(f, 3, "Carol");
	const auto world = WorldStates(Received(f, 3));
	REQUIRE(world.size() == 1);
	CHECK(world[0].pickedUp == std::vector<std::uint32_t>{ ITEM });
}

// The receiving games judge a live pickup by the picker's stand-in: the server names the picker itself, whatever the
// report claims, and passes on where the item lay as the picker's game said.
TEST("server world: a pickup is relayed with its sender as the picker, and its place")
{
	constexpr std::uint32_t OTHER = 0x0003C002;
	Fixture                 f;
	const auto              alice = JoinAs(f, 1, "Alice");
	const auto              bob = JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	// Alice's report names Bob as the picker: it goes on as hers.
	const Protocol::RefPickedUp placed{ ITEM, bob, true, 0, 0x0000003C, { 1024.0f, -512.0f, 96.0f } };
	f.fake->Deliver(1, Protocol::Encode(placed, MT::kReportPickup));
	const auto toBob = Decoded(Received(f, 2), MT::kRefPickedUp, Protocol::DecodeRefPickedUp);
	REQUIRE(toBob.size() == 1);
	CHECK(toBob[0].refId == ITEM);
	CHECK(toBob[0].playerId == alice);
	CHECK(toBob[0].placed);
	CHECK(toBob[0].cell == 0);
	CHECK(toBob[0].worldspace == 0x0000003Cu);
	CHECK(toBob[0].position == placed.position);
	CHECK(Count(Received(f, 1), MT::kRefPickedUp) == 0);

	// One with no place is passed on with none, still stamped.
	f.fake->Deliver(2, Protocol::Encode(Protocol::RefPickedUp{ OTHER, 999 }, MT::kReportPickup));
	const auto toAlice = Decoded(Received(f, 1), MT::kRefPickedUp, Protocol::DecodeRefPickedUp);
	REQUIRE(toAlice.size() == 1);
	CHECK(toAlice[0].refId == OTHER);
	CHECK(toAlice[0].playerId == bob);
	CHECK(!toAlice[0].placed);

	// A place no game holds (both a cell and a worldspace) is no pickup at all.
	f.fake->Deliver(1, Protocol::Encode(Protocol::RefPickedUp{ 0x0003C003, 0, true, 0x0001A2B3, 0x0000003C, { 1.0f, 2.0f, 3.0f } }, MT::kReportPickup));
	CHECK(Count(Received(f, 2), MT::kRefPickedUp) == 0);

	// A joiner's world state names the pickups alone: no picker, no place (a catch-up, judged as one).
	JoinAs(f, 3, "Carol");
	const auto world = WorldStates(Received(f, 3));
	REQUIRE(world.size() == 1);
	CHECK(std::ranges::is_permutation(world[0].pickedUp, std::vector<std::uint32_t>{ ITEM, OTHER }));
}

// A plugin's item a player picked up goes back into their world as that same reference when they drop it again (outside
// the session, or a drop not given): sent their own pickup in a world state, their game took it away for good.
TEST("server world: a player is never sent their own pickups in a world state, after a load, a rejoin or a restart")
{
	constexpr std::uint32_t OTHER = 0x0003C002;
	const TempSessionFile   file;
	Server::Options         options;
	options.sessionFile = file.path.string();
	std::uint64_t session = 0;
	const auto    has = [](const std::vector<Protocol::WorldState>& a_world, std::uint32_t a_ref) {
		return std::ranges::any_of(a_world, [&](const Protocol::WorldState& a_state) { return std::ranges::find(a_state.pickedUp, a_ref) != a_state.pickedUp.end(); });
	};
	{
		Fixture    f{ options };
		const auto welcome = f.Join(1, Fixture::MakeHello("Alice", 0xA));
		REQUIRE(welcome);
		session = welcome->sessionId;
		JoinAs(f, 2, "Bob", 0xB);
		Clear(f, { 1, 2 });
		f.fake->Deliver(1, Pickup(ITEM));
		f.fake->Deliver(2, Pickup(OTHER));
		f.fake->Deliver(2, Pickup(ITEM));  // already Alice's
		Clear(f, { 1, 2 });

		// Alice loads a save: Bob's pickup, not her own.
		f.fake->Deliver(1, Protocol::Encode(Protocol::WorldRequest{ session, 0, Protocol::WorldRequest::kLoad }));
		auto alice = WorldStates(Received(f, 1));
		REQUIRE(!alice.empty());
		CHECK(!has(alice, ITEM));
		CHECK(has(alice, OTHER));
		// Bob rejoins: Alice's, not his own.
		f.fake->Drop(2);
		JoinAs(f, 3, "Bob", 0xB);
		auto bob = WorldStates(Received(f, 3));
		CHECK(has(bob, ITEM));
		CHECK(!has(bob, OTHER));
		// A newcomer gets both.
		JoinAs(f, 4, "Carol", 0xC);
		const auto carol = WorldStates(Received(f, 4));
		CHECK(has(carol, ITEM));
		CHECK(has(carol, OTHER));
	}  // stopping saves
	const auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	CHECK(saved->pickedUp.size() == 2);
	CHECK(saved->pickers.size() == 2);
	{
		Fixture    f{ options };
		const auto welcome = f.Join(1, Fixture::MakeHello("Alice", 0xA));
		REQUIRE(welcome);
		CHECK(welcome->sessionId == session);
		const auto alice = WorldStates(Received(f, 1));
		CHECK(!has(alice, ITEM));
		CHECK(has(alice, OTHER));
		JoinAs(f, 2, "Bob", 0xB);
		const auto bob = WorldStates(Received(f, 2));
		CHECK(has(bob, ITEM));
		CHECK(!has(bob, OTHER));
	}
}

TEST("server world: door states are relayed when they change, and the latest is kept")
{
	using RS = Protocol::RefState;
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Door(DOOR, RS::kYes, RS::kNo));
	auto states = Decoded(Received(f, 2), MT::kRefStateChanged, Protocol::DecodeRefState);
	REQUIRE(states.size() == 1);
	CHECK(states[0].SameState(RS{ DOOR, RS::kYes, RS::kNo }));
	CHECK(states[0].playerId == 1);
	// The reporter hears the session's answer, as nobody's: what it kept (its own report, here).
	const auto echoed = Decoded(Received(f, 1), MT::kRefStateChanged, Protocol::DecodeRefState);
	REQUIRE(echoed.size() == 1);
	CHECK(echoed[0].SameState(RS{ DOOR, RS::kYes, RS::kNo }));
	CHECK(echoed[0].playerId == 0);

	// No change: no answer. An unlock is passed on again (it may have locked in the others' games since), as its reporter's.
	f.fake->Deliver(1, Door(DOOR, RS::kYes, RS::kNo));
	f.fake->Deliver(1, Door(RUNTIME, RS::kYes, RS::kNo));
	states = Decoded(Received(f, 2), MT::kRefStateChanged, Protocol::DecodeRefState);
	REQUIRE(states.size() == 1);
	CHECK(states[0].SameState(RS{ DOOR, RS::kYes, RS::kNo }));
	CHECK(states[0].playerId == 1);
	CHECK(Count(Received(f, 1), MT::kRefStateChanged) == 0);

	f.fake->Deliver(2, Door(DOOR, RS::kNo, RS::kYes));
	states = Decoded(Received(f, 1), MT::kRefStateChanged, Protocol::DecodeRefState);
	REQUIRE(states.size() == 1);
	CHECK(states[0].SameState(RS{ DOOR, RS::kNo, RS::kYes }));
	Clear(f, { 1, 2 });

	// A lock said again, or a thing with no lock, is nothing to pass on.
	f.fake->Deliver(2, Door(DOOR, RS::kNo, RS::kYes));
	CHECK(Count(Received(f, 1), MT::kRefStateChanged) == 0);
	CHECK(Count(Received(f, 2), MT::kRefStateChanged) == 0);
	f.fake->Deliver(1, Door(DOOR, RS::kYes, RS::kUnknown));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Door(DOOR, RS::kYes, RS::kUnknown));
	CHECK(Count(Received(f, 2), MT::kRefStateChanged) == 0);
	f.fake->Deliver(2, Door(DOOR, RS::kNo, RS::kYes));
	Clear(f, { 1, 2 });

	JoinAs(f, 3, "Carol");
	const auto world = WorldStates(Received(f, 3));
	REQUIRE(world.size() == 1);
	REQUIRE(world[0].refStates.size() == 1);
	CHECK((world[0].refStates[0] == RS{ DOOR, RS::kNo, RS::kYes }));
}

// ---- quests -----------------------------------------------------------------------------

TEST("server world: quest stages are relayed once, stamped with who did them, and late joiners get them in order")
{
	Fixture f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Stage(QUEST, 10));
	f.fake->Deliver(2, Stage(QUEST2, 5));
	f.fake->Deliver(1, Protocol::Encode(Protocol::QuestStage{ QUEST, 20, bob }, MT::kReportQuestStage));  // claims Bob did it
	f.fake->Deliver(2, Stage(QUEST, 10));  // already known
	f.fake->Deliver(1, Stage(QUEST, 20));
	f.fake->Deliver(1, Stage(RUNTIME, 1));
	f.fake->Deliver(1, Stage(0, 1));

	// The sender's id is stamped by the server, whatever the sender said: a stage that moves the
	// player is only followed by a friend standing with the one who did it.
	const auto toBob = Decoded(Received(f, 2), MT::kQuestStage, Protocol::DecodeQuestStage);
	CHECK((toBob == std::vector<Protocol::QuestStage>{ { QUEST, 10, alice }, { QUEST, 20, alice } }));
	const auto toAlice = Decoded(Received(f, 1), MT::kQuestStage, Protocol::DecodeQuestStage);
	CHECK((toAlice == std::vector<Protocol::QuestStage>{ { QUEST2, 5, bob } }));

	// Caught up from the session, nobody is "with" the one who did it: no id.
	JoinAs(f, 3, "Carol");
	const auto world = WorldStates(Received(f, 3));
	REQUIRE(world.size() == 1);
	CHECK((world[0].questStages == std::vector<Protocol::QuestStage>{ { QUEST, 10 }, { QUEST2, 5 }, { QUEST, 20 } }));
}

TEST("server world: a radiant run's start goes to the others with how its job was given, stamped with whose run it is")
{
	Fixture f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	// A Minutemen job Preston gave in Alice's game; the sender's own id is whatever it says.
	const Protocol::RadiantStart start{ 999, QUEST, 7, {}, { 10 }, Protocol::RADIANT_INTRO_PRESTON };
	f.fake->Deliver(1, Protocol::Encode(start, MT::kReportRadiantStart));
	Received(f, 1);
	const auto toBob = Decoded(Received(f, 2), MT::kRadiantStarted, Protocol::DecodeRadiantStart);
	REQUIRE(toBob.size() == 1);
	auto expected = start;
	expected.playerId = alice;  // the run's origin, stamped by the server
	CHECK(toBob[0] == expected);
	CHECK(toBob[0].intro == Protocol::RADIANT_INTRO_PRESTON);
}

TEST("server world: the globals a stage carries go with it to the others as it came, and to a late joiner with the session's stages")
{
	Fixture f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	// Home Sweet Home's end with the gangs' ranks, then Power Play's 8 with the enemy gang and the parks' owners.
	const Protocol::QuestStage end{ QUEST, 500, 0, { { 0x0100880C, 1.0f }, { 0x0100880D, 3.0f }, { 0x0100880E, 2.0f } } };
	const Protocol::QuestStage gangs{ QUEST2, 8, 0, { { 0x0100D370, 2.0f }, { 0x0103E418, 1.0f }, { 0x0103E419, 3.0f } } };
	f.fake->Deliver(1, Protocol::Encode(end, MT::kReportQuestStage));
	f.fake->Deliver(1, Protocol::Encode(gangs, MT::kReportQuestStage));
	f.fake->Deliver(1, Stage(QUEST2, 20));
	// Again with other values: the session keeps the first (a stage is kept once).
	f.fake->Deliver(2, Protocol::Encode(Protocol::QuestStage{ QUEST2, 8, 0, { { 0x0100D370, 3.0f } } }, MT::kReportQuestStage));

	const auto toBob = Decoded(Received(f, 2), MT::kQuestStage, Protocol::DecodeQuestStage);
	REQUIRE(toBob.size() == 3);
	CHECK(toBob[0].playerId == alice);
	CHECK(toBob[0].globals == end.globals);
	CHECK(toBob[1].globals == gangs.globals);
	CHECK(toBob[2].globals.empty());

	JoinAs(f, 3, "Carol");
	const auto world = WorldStates(Received(f, 3));
	REQUIRE(world.size() == 1);
	REQUIRE(world[0].questStages.size() == 3);
	CHECK(world[0].questStages[0].globals == end.globals);
	CHECK(world[0].questStages[1].globals == gangs.globals);
	CHECK(world[0].questStages[2].globals.empty());
	CHECK(world[0].questStages[1].playerId == 0);
}

TEST("server world: a stage kept without its globals takes them from a later report of it; one kept with them keeps them")
{
	Fixture f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	// Home Sweet Home's end reported bare (an older build's report), then by the host with the ranks: the session takes
	// them; a third report with other ranks changes nothing.
	const Protocol::QuestStage bare{ QUEST, 500 };
	const Protocol::QuestStage ranks{ QUEST, 500, 0, { { 0x0100880C, 1.0f }, { 0x0100880D, 3.0f }, { 0x0100880E, 2.0f } } };
	const Protocol::QuestStage other{ QUEST, 500, 0, { { 0x0100880C, 3.0f }, { 0x0100880D, 1.0f }, { 0x0100880E, 2.0f } } };
	f.fake->Deliver(2, Protocol::Encode(bare, MT::kReportQuestStage));
	f.fake->Deliver(1, Protocol::Encode(ranks, MT::kReportQuestStage));
	f.fake->Deliver(1, Protocol::Encode(other, MT::kReportQuestStage));
	CHECK(f.LoggedSoon(std::format("{:08X} stage 500 was kept without its globals; player {}'s report of it fills in 3", QUEST, alice)));

	// Those in the session heard the bare one once and nothing since (they had it bare, or did it themselves).
	const auto toAlice = Decoded(Received(f, 1), MT::kQuestStage, Protocol::DecodeQuestStage);
	REQUIRE(toAlice.size() == 1);
	CHECK(toAlice[0].globals.empty());
	CHECK(Decoded(Received(f, 2), MT::kQuestStage, Protocol::DecodeQuestStage).empty());

	// A joiner gets it with the ranks that filled it in.
	JoinAs(f, 3, "Carol");
	const auto world = WorldStates(Received(f, 3));
	REQUIRE(world.size() == 1);
	REQUIRE(world[0].questStages.size() == 1);
	CHECK(world[0].questStages[0].globals == ranks.globals);

	// A bare report of a stage kept with globals is nothing new either.
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(2, Protocol::Encode(bare, MT::kReportQuestStage));
	CHECK(Decoded(Received(f, 1), MT::kQuestStage, Protocol::DecodeQuestStage).empty());
	JoinAs(f, 4, "Dave");
	const auto later = WorldStates(Received(f, 4));
	REQUIRE(later.size() == 1);
	REQUIRE(later[0].questStages.size() == 1);
	CHECK(later[0].questStages[0].globals == ranks.globals);
}

TEST("server session file: a session saved with a bare stage (a file from before its layout 45) takes the globals the host reports for it after a restart, and keeps them")
{
	const TempSessionFile file;
	Server::Options       options;
	options.sessionFile = file.path.string();
	const Protocol::QuestStage ranks{ QUEST, 500, 0, { { 0x0100880C, 1.0f }, { 0x0100880D, 3.0f }, { 0x0100880E, 2.0f } } };
	{
		Fixture f{ options };
		REQUIRE(f.Join(1, Fixture::MakeHello("Alice", 0xA11CE)));
		f.fake->Deliver(1, Stage(QUEST, 500));  // bare: written as layout 44, as a 0.16.x server wrote it
		Clear(f, { 1 });
	}
	{
		Fixture f{ options };
		REQUIRE(f.Join(1, Fixture::MakeHello("Alice", 0xA11CE)));
		CHECK(f.Logged("loaded the saved session"));
		f.fake->Deliver(1, Protocol::Encode(ranks, MT::kReportQuestStage));  // the host's baseline, with the ranks
		Clear(f, { 1 });
		REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
		const auto world = WorldStates(Received(f, 2));
		REQUIRE(world.size() == 1);
		REQUIRE(world[0].questStages.size() == 1);
		CHECK(world[0].questStages[0].globals == ranks.globals);
	}
	{
		Fixture f{ options };
		REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
		const auto world = WorldStates(Received(f, 2));
		REQUIRE(world.size() == 1);
		REQUIRE(world[0].questStages.size() == 1);
		CHECK(world[0].questStages[0].globals == ranks.globals);
	}
}

TEST("server session file: a stage's globals survive a server restart with the session")
{
	const TempSessionFile file;
	Server::Options       options;
	options.sessionFile = file.path.string();
	const Protocol::QuestStage gangs{ QUEST2, 8, 0, { { 0x0100D370, 2.0f }, { 0x0103E418, 1.0f } } };
	{
		Fixture f{ options };
		REQUIRE(f.Join(1, Fixture::MakeHello("Alice", 0xA11CE)));
		f.fake->Deliver(1, Stage(QUEST, 10));
		f.fake->Deliver(1, Protocol::Encode(gangs, MT::kReportQuestStage));
		Clear(f, { 1 });
	}  // stopping saves
	{
		Fixture f{ options };
		REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
		CHECK(f.Logged("loaded the saved session"));
		const auto world = WorldStates(Received(f, 2));
		REQUIRE(world.size() == 1);
		REQUIRE(world[0].questStages.size() == 2);
		CHECK(world[0].questStages[0].globals.empty());
		CHECK(world[0].questStages[1].quest == QUEST2);
		CHECK(world[0].questStages[1].globals == gangs.globals);
	}
}

// The server doesn't order stages: it keeps every distinct stage it hears of, in the order it
// heard them, and each game decides (QuestSync only ever moves a quest forward). Quest stages
// needn't be set in numeric order, so an earlier number isn't necessarily stale.
TEST("server world: a lower stage of a quest is still passed on")
{
	Fixture f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Stage(QUEST, 20));
	f.fake->Deliver(1, Stage(QUEST, 10));
	const auto stages = Decoded(Received(f, 2), MT::kQuestStage, Protocol::DecodeQuestStage);
	CHECK((stages == std::vector<Protocol::QuestStage>{ { QUEST, 20, alice }, { QUEST, 10, alice } }));
}

TEST("server world: a completed quest is relayed with the sender's player ID")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Protocol::Encode(Protocol::QuestDone{ 999, QUEST }, MT::kReportQuestDone));
	f.fake->Deliver(1, Protocol::Encode(Protocol::QuestDone{ 0, RUNTIME }, MT::kReportQuestDone));
	const auto done = Decoded(Received(f, 2), MT::kQuestDone, Protocol::DecodeQuestDone);
	REQUIRE(done.size() == 1);
	CHECK(done[0].playerId == alice);
	CHECK(done[0].quest == QUEST);
	CHECK(Count(Received(f, 1), MT::kQuestDone) == 0);
}

// ---- NPC ownership ----------------------------------------------------------------------

TEST("server world: the first claim on an NPC wins and everyone is told")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Claim(NPC));
	const auto toAlice = Owners(Received(f, 1));
	CHECK(toAlice.size() == 1);
	CHECK(HasOwner(toAlice, NPC, alice));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, alice));

	// Claiming it again changes nothing.
	f.fake->Deliver(1, Claim(NPC));
	CHECK(Owners(Received(f, 1)).empty());
	CHECK(Owners(Received(f, 2)).empty());
}

TEST("server world: a claim on someone else's NPC is answered with its owner, to the claimer only")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2 });

	f.fake->Deliver(2, Claim(NPC));
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));  // moments after Alice got it
	const auto toBob = Owners(Received(f, 2));
	REQUIRE(toBob.size() == 2);
	CHECK(HasOwner(toBob, NPC, alice));
	CHECK(std::ranges::all_of(toBob, [&](const auto& a_owner) { return a_owner.playerId == alice; }));
	CHECK(Owners(Received(f, 1)).empty());
}

TEST("server world: fighting another player's NPC takes it over after the cooldown")
{
	Fixture    f;
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2 });

	f.Advance(5100ms);  // TAKEOVER_COOLDOWN
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, bob));

	// And it doesn't trade straight back.
	f.fake->Deliver(1, Claim(NPC, Reason::kInteract));
	CHECK(Owners(Received(f, 2)).empty());
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
}

namespace
{
	// The runner's state of an NPC it runs, outdoors in the Commonwealth at (a_x, 0, 0).
	auto PlacedState(std::uint32_t a_ref, float a_x)
	{
		Protocol::ActorState state;
		state.refId = a_ref;
		state.worldspace = 0x0000003C;
		state.x = a_x;
		return Protocol::Encode(std::vector<Protocol::ActorState>{ state }, MT::kActorStates);
	}
}

TEST("server world: a claim from far from where another game runs the NPC is refused, and the claimer told who runs it")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	const auto mallory = JoinAs(f, 3, "Mallory");
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, 300.0f, 0.0f));
	f.fake->Deliver(3, StateAt(1, -90000.0f, 40000.0f));  // across the map
	f.fake->Deliver(1, Claim(NPC));
	f.fake->Deliver(1, PlacedState(NPC, 500.0f));  // Alice's game runs it beside her
	Clear(f, { 1, 2, 3 });
	f.Advance(5100ms);  // TAKEOVER_COOLDOWN

	// Mallory says she fights it, and then that it follows her: neither takes it over, and she is told it is Alice's.
	f.fake->Deliver(3, Claim(NPC, Reason::kInteract));
	f.fake->Deliver(3, Claim(NPC, Reason::kCompanion));
	const auto toMallory = Owners(Received(f, 3));
	REQUIRE(toMallory.size() == 2);
	CHECK(std::ranges::all_of(toMallory, [&](const auto& a_owner) { return a_owner.refId == NPC && a_owner.playerId == alice; }));
	CHECK(Owners(Received(f, 1)).empty());
	CHECK(Owners(Received(f, 2)).empty());
	CHECK(f.LoggedSoon(std::format("server: player {}'s claim on {:08X} refused: far from where player {}'s game has it", mallory, NPC, alice)));

	// Alice's game lets it go: for a while yet, where her game had it still judges a claim, so Mallory's offer to run it
	// is not granted either.
	f.fake->Deliver(1, Release(NPC));
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(3, Claim(NPC));
	CHECK(Owners(Received(f, 3)).empty());
	CHECK(Owners(Received(f, 1)).empty());
}

TEST("server world: a claim from near where another game runs the NPC is granted as before")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, 300.0f, 0.0f));
	f.fake->Deliver(1, Claim(NPC));
	f.fake->Deliver(1, PlacedState(NPC, 500.0f));
	Clear(f, { 1, 2 });
	f.Advance(5100ms);  // TAKEOVER_COOLDOWN

	// Bob, beside Alice, fights it and takes it over.
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, bob));

	// Bob's game runs it at 600 and lets it go; Alice, a few cells off for a while by now (it is near the edge of what her
	// game has loaded), offers to run it: granted.
	f.fake->Deliver(2, PlacedState(NPC, 600.0f));
	f.fake->Deliver(1, StateAt(2, 20000.0f, 0.0f));
	f.fake->Deliver(2, Release(NPC));
	Clear(f, { 1, 2 });
	f.Advance(31s);  // LEFT_GRACE: she is no longer where she was either
	f.fake->Deliver(1, Claim(NPC));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, alice));
}

TEST("server world: a claim on an NPC no other game has said where it is, or let go long ago, is granted from anywhere")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	const auto mallory = JoinAs(f, 2, "Mallory");
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, -90000.0f, 40000.0f));
	Clear(f, { 1, 2 });

	// First sight: nobody has run it, so there is nothing to judge the claim by.
	f.fake->Deliver(2, Claim(NPC));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, mallory));

	// Alice's game ran another one beside her and let it go long ago: it may have walked on unloaded (a caravan), and
	// Mallory's game, which has it loaded now, runs it.
	f.fake->Deliver(1, Claim(NPC2));
	f.fake->Deliver(1, PlacedState(NPC2, 500.0f));
	f.fake->Deliver(1, Release(NPC2));
	Clear(f, { 1, 2 });
	f.Advance(61s);  // CLAIM_SPOT_FRESH
	f.fake->Deliver(2, Claim(NPC2));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC2, mallory));
}

TEST("server world: a player's own companion is theirs to run from wherever another game has it")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, 300.0f, 0.0f));
	f.fake->Deliver(2, Protocol::Encode(Protocol::CompanionReport{ NPC, true }));  // Bob recruits it
	f.fake->Deliver(1, Claim(NPC));
	f.fake->Deliver(1, PlacedState(NPC, 500.0f));  // Alice's game runs it, where it stood
	Clear(f, { 1, 2 });

	// It followed Bob through a door Alice's copy didn't take, or fast travel: his game claims it from far away.
	f.fake->Deliver(2, StateAt(2, 0.0f, 0.0f, 0.0f, 0x000ABCDE));
	Clear(f, { 2 });
	f.Advance(31s);  // LEFT_GRACE: he is no longer where he was either
	f.fake->Deliver(2, Claim(NPC, Reason::kCompanion));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
}

TEST("server world: an NPC down in its runner's game is taken over by nobody, a hit's claim or a companion claim, till its runner's states say it is up")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));  // Alice's game runs Scribe Haylen
	Clear(f, { 1, 2 });

	// Knocked down in Alice's game: her states say so. Past the cooldown, Bob's ghoul's blow takes his copy down too and
	// claims her (a kill as his game saw it), and his own shot does: both refused, and he is told she is Alice's.
	f.fake->Deliver(1, LifeState(NPC, true));
	f.Advance(5100ms);  // TAKEOVER_COOLDOWN
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	f.fake->Deliver(2, Claim(NPC, Reason::kCompanion));
	f.fake->Deliver(2, Claim(NPC, Reason::kUnowned));
	const auto toBob = Owners(Received(f, 2));
	CHECK(!toBob.empty());
	CHECK(std::ranges::all_of(toBob, [&](const auto& a_owner) { return a_owner.refId == NPC && a_owner.playerId == alice; }));
	CHECK(Owners(Received(f, 1)).empty());

	// Only her runner's word counts: Bob's game saying she is up changes nothing.
	f.fake->Deliver(2, LifeState(NPC, false));
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, alice));
	CHECK(Owners(Received(f, 1)).empty());

	// Up again in Alice's game: Bob's next shot takes her over, as before.
	f.fake->Deliver(1, LifeState(NPC, false));
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, bob));

	// Down in Bob's game now, and his game says so: Alice's shot can't take her back till it says she is up. (Alice's
	// own state saying down is no runner's word: Bob's up state after it is what counts.)
	f.fake->Deliver(2, LifeState(NPC, true));
	f.Advance(5100ms);
	f.fake->Deliver(1, Claim(NPC, Reason::kInteract));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
	CHECK(Owners(Received(f, 2)).empty());
	f.fake->Deliver(2, LifeState(NPC, false));
	f.fake->Deliver(1, LifeState(NPC, true));
	f.fake->Deliver(1, Claim(NPC, Reason::kInteract));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, alice));
}

TEST("server world: an NPC down in its runner's game goes to whoever claims it once its runner lets it go or leaves, and the new runner's states keep it")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	f.fake->Deliver(1, Claim(NPC));
	f.fake->Deliver(1, LifeState(NPC, true));
	Clear(f, { 1, 2, 3 });

	// Alice's game lets her go down (unloaded there): nobody runs her, and the first offer takes her as she is.
	f.fake->Deliver(1, Release(NPC));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, 0));
	f.fake->Deliver(2, Claim(NPC));
	CHECK(HasOwner(Owners(Received(f, 3)), NPC, bob));
	// Bob's game keeps her down (CopyDown: the new runner takes her down as she is) and says so: Carol can't take her.
	f.fake->Deliver(2, LifeState(NPC, true));
	f.Advance(5100ms);
	f.fake->Deliver(3, Claim(NPC, Reason::kInteract));
	CHECK(HasOwner(Owners(Received(f, 3)), NPC, bob));
	Clear(f, { 1, 2 });

	// Bob leaves while she is down: nobody runs her, and Alice's offer takes her.
	f.fake->Drop(2);
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, 0));
	Clear(f, { 3 });
	f.fake->Deliver(1, Claim(NPC));
	CHECK(HasOwner(Owners(Received(f, 3)), NPC, alice));
}

TEST("server world: two players shooting one raider leave it with whoever hit it first while they keep hitting it; it changes hands once the first stops")
{
	Server::Options options;
	options.takeoverCooldown = 1000s;  // long, crossed with Fixture::Advance: a busy PC can't make a gap below too long for it
	Fixture    f{ options };
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));  // Alice's game runs the raider
	Clear(f, { 1, 2 });

	// Bob's shot: his game says what it took off its copy, and asks to take the raider over. It changed hands moments
	// ago, so it stays Alice's, and his damage reaches her game to deal.
	const auto bobShoots = [&] {
		f.fake->Deliver(2, Damage(NPC, 0.1f));
		f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	};
	bobShoots();
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, alice));
	const auto toAlice = Received(f, 1);
	CHECK(Owners(toAlice).empty());
	CHECK(Count(toAlice, MT::kActorDamaged) == 1);

	// Alice shoots it too: her game claims it again with her hit (NpcSync::OnLocalInteraction), as it does while she
	// talks to one, and reports its health. Nobody is told anything.
	f.Advance(600s);
	f.fake->Deliver(1, Claim(NPC, Reason::kInteract));
	f.fake->Deliver(1, Health(NPC, 0.7f));
	CHECK(Owners(Received(f, 1)).empty());
	CHECK(Owners(Received(f, 2)).empty());

	// Bob's next shot, past the cooldown since the raider became hers but within it of her hit: still hers, and his
	// damage still lands in her game. No change of hands restarts its AI.
	f.fake->Settle();
	f.Advance(500s);
	bobShoots();
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, alice));
	const auto toAliceAgain = Received(f, 1);
	CHECK(Owners(toAliceAgain).empty());
	CHECK(Count(toAliceAgain, MT::kActorDamaged) == 1);

	// Alice stops shooting: the cooldown after her last hit over, Bob's next shot takes it over, as before.
	f.fake->Settle();
	f.Advance(1100s);
	bobShoots();
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, bob));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
	// And her shot now doesn't take it straight back.
	f.fake->Deliver(1, Claim(NPC, Reason::kInteract));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
	CHECK(Owners(Received(f, 2)).empty());
}

TEST("server world: nobody takes over an NPC its runner's player talks to, with a hit, a talk or a companion claim; once the talk is over they can")
{
	Server::Options options;
	options.takeoverCooldown = 1000s;  // long, crossed with Fixture::Advance
	Fixture    f{ options };
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));  // Alice's game runs Codsworth
	Clear(f, { 1, 2 });

	// Alice talks to him: her status names him. Past the cooldown, Bob's talk, hit or companion claim takes nothing: moved
	// mid-conversation, his AI would start over in Bob's game, out of her conversation's scene.
	const auto status = [&](std::uint32_t a_talkingTo) {
		Protocol::PlayerStatus talk;
		talk.talkingTo = a_talkingTo;
		f.fake->Deliver(1, Protocol::Encode(talk, MT::kReportStatus));
	};
	f.Advance(1100s);
	status(NPC);
	Clear(f, { 1, 2 });
	for (const auto reason : { Reason::kInteract, Reason::kCompanion }) {
		f.fake->Deliver(2, Claim(NPC, reason));
		CHECK(HasOwner(Owners(Received(f, 2)), NPC, alice));
		CHECK(Owners(Received(f, 1)).empty());
	}
	CHECK(f.Logged(std::format("server: player {}'s takeover of {:08X} refused: player {}, whose game runs it, is talking to it", bob, NPC, alice)));

	// A status not heard for a while (her game hung) holds nothing: Bob's claim takes it.
	f.Advance(9s);
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, bob));
}

TEST("server world: a talk to another NPC holds nothing of this one")
{
	Server::Options options;
	options.takeoverCooldown = 1000s;
	Fixture    f{ options };
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2 });  // her claim handled before the clock moves on
	f.Advance(1100s);
	Protocol::PlayerStatus talk;
	talk.talkingTo = NPC2;
	f.fake->Deliver(1, Protocol::Encode(talk, MT::kReportStatus));
	Clear(f, { 1, 2 });
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, bob));
}

TEST("server world: a companion claim takes an NPC over once its runner's player stops talking to it")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2 });
	Protocol::PlayerStatus talk;
	talk.talkingTo = NPC;
	f.fake->Deliver(1, Protocol::Encode(talk, MT::kReportStatus));
	f.fake->Deliver(2, Claim(NPC, Reason::kCompanion));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, alice));
	talk.talkingTo = 0;
	f.fake->Deliver(1, Protocol::Encode(talk, MT::kReportStatus));
	Clear(f, { 1, 2 });
	f.fake->Deliver(2, Claim(NPC, Reason::kCompanion));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
}

TEST("server world: an NPC's health is said by the game that runs it; the last word of the game that ran it before a takeover never sets it back")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2 });

	// Alice's game runs it: its word reaches Bob's copy.
	f.fake->Deliver(1, Health(NPC, 0.9f));
	CHECK(Count(Received(f, 2), MT::kActorHealth) == 1);

	// Bob's shot takes it over. Alice's game had a report on its way, sent before it heard: in Bob's game, now the one
	// that runs it, it set the NPC back to 0.9, undoing the shot (and his game then shared that as where it stood). Now
	// it goes to Bob's game alone, for TakeoverWord::WINDOW, as her game's last word: his game takes off only what it says
	// beyond his own reading (HandOverWord), never sets the NPC by it. Nobody else hears it.
	f.Advance(5100ms);  // TAKEOVER_COOLDOWN
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
	Clear(f, { 2 });
	f.fake->Deliver(1, Health(NPC, 0.9f));
	const auto word = Decoded(Received(f, 2), MT::kActorHealth, Protocol::DecodeActorHealth);
	REQUIRE(word.size() == 1);
	CHECK(word[0].health == 0.9f);
	CHECK(f.Logged(std::format("health of {:08X} from player {}, who ran it until it was taken over, sent to player {} alone", NPC, alice, bob)));
	// After the window her report is stale only: dropped.
	f.Advance(std::chrono::duration_cast<std::chrono::milliseconds>(TakeoverWord::WINDOW));
	Clear(f, { 2 });
	f.fake->Deliver(1, Health(NPC, 0.9f));
	CHECK(Count(Received(f, 2), MT::kActorHealth) == 0);
	CHECK(f.Logged(std::format("health of {:08X} from player {} not passed on: player {} runs it", NPC, alice, bob)));
	// Her hits on her copy now go as damage, which Bob's game takes off; his game's word on its health reaches her.
	f.fake->Deliver(1, Protocol::Encode(Protocol::ActorHealth{ NPC, 0.1f }, MT::kReportDamage));
	CHECK(Count(Received(f, 2), MT::kActorDamaged) == 1);
	f.fake->Deliver(2, Health(NPC, 0.6f));
	const auto toAlice = Decoded(Received(f, 1), MT::kActorHealth, Protocol::DecodeActorHealth);
	REQUIRE(toAlice.size() == 1);
	CHECK(toAlice[0].health == 0.6f);

	// One nobody runs: anyone's word is passed on (each game that has it runs its own).
	f.fake->Deliver(2, Health(NPC2, 0.4f));
	CHECK(Count(Received(f, 1), MT::kActorHealth) == 1);
	// Her report of the NPC still counts as fighting it: her kill of it is believed.
	f.fake->Deliver(1, Health(NPC, 0.5f));
	f.fake->Deliver(1, Death(NPC, true));
	const auto deaths = Decoded(Received(f, 2), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].playerId == alice);
}

// ---- health for whoever comes later (NpcHealths) ----------------------------------------------

namespace
{
	// The health the server sent a_peer, by NPC (the last of each).
	std::map<std::uint32_t, float> HealthsSent(Fixture& a_f, PeerId a_peer)
	{
		std::map<std::uint32_t, float> out;
		for (const auto& health : Decoded(Received(a_f, a_peer), MT::kActorHealth, Protocol::DecodeActorHealth)) {
			out[health.refId] = health.health;
		}
		return out;
	}
}

TEST("server world: a late joiner is told the health of the hurt NPCs others run; not one at full health, nor the dead, nor one nobody runs")
{
	// A player who joins mid-fight: before, nothing told their game how hurt the raiders were, and their copies stood at
	// full health until each one was hit again.
	constexpr std::uint32_t NPC4 = 0x0001F004;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	f.fake->Deliver(1, Claim(std::vector<Protocol::ActorClaim>{ { NPC, Reason::kUnowned }, { NPC2, Reason::kUnowned }, { NPC3, Reason::kUnowned } }));
	f.fake->Deliver(1, Health(NPC, 0.4f));   // hurt
	f.fake->Deliver(1, Health(NPC2, 1.0f));  // her game's first reading of one it came to run: never hurt
	f.fake->Deliver(1, Health(NPC3, 0.5f));
	f.fake->Deliver(1, Death(NPC3));         // a death is shared as one
	f.fake->Deliver(1, Health(NPC4, 0.3f));  // nobody runs it: each game that has it runs its own
	Clear(f, { 1 });

	JoinAs(f, 2, "Bob");
	const auto sent = HealthsSent(f, 2);
	CHECK((sent == std::map<std::uint32_t, float>{ { NPC, 0.4f } }));
	CHECK(f.Logged("told the health of 1 hurt NPCs others run"));
	// Alice heard nothing more of her own NPC.
	CHECK(Count(Received(f, 1), MT::kActorHealth) == 0);
}

TEST("server world: a game that rejoins after a crash, or loads a save, is told where the NPCs others run stand; the one that runs them is not")
{
	Fixture    f;
	JoinAs(f, 1, "Alice", 0xA11CE);
	JoinAs(f, 2, "Bob", 0xB0B);
	f.fake->Deliver(1, Claim(NPC));
	f.fake->Deliver(1, Health(NPC, 0.8f));
	f.fake->Deliver(1, Health(NPC, 0.25f));  // the last word is what counts
	Clear(f, { 1, 2 });

	// Bob's game crashed and he joins again, before the old connection timed out.
	JoinAs(f, 3, "Bob", 0xB0B);
	CHECK((HealthsSent(f, 3) == std::map<std::uint32_t, float>{ { NPC, 0.25f } }));

	// He loads a save: his copies go back to the save's health, so he is told again.
	f.fake->Deliver(3, Protocol::Encode(Protocol::WorldRequest{ 12345, 0 }));
	CHECK((HealthsSent(f, 3) == std::map<std::uint32_t, float>{ { NPC, 0.25f } }));

	// Alice's game runs it: her own load goes by her own reading (HealthShare reports it), not the session's.
	f.fake->Deliver(1, Protocol::Encode(Protocol::WorldRequest{ 12345, 0 }));
	CHECK(HealthsSent(f, 1).empty());
}

TEST("server world: the health maximum a runner says goes on with its report, and to a joiner with the health kept")
{
	// Health crosses as a share of the sender's maximum. The maximum itself now goes with it, so a game whose copy has
	// another one can say so; before, nothing told it.
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(std::vector<Protocol::ActorClaim>{ { NPC, Reason::kUnowned }, { NPC2, Reason::kUnowned } }));
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Health(NPC, 0.5f, 185.0f));
	const auto live = Decoded(Received(f, 2), MT::kActorHealth, Protocol::DecodeActorHealth);
	REQUIRE(live.size() == 1);
	CHECK(live[0].health == 0.5f);
	CHECK(live[0].maximum == 185.0f);
	// A later report with another maximum (a script set it in her game), and one NPC whose game says none.
	f.fake->Deliver(1, Health(NPC, 0.4f, 370.0f));
	f.fake->Deliver(1, Health(NPC2, 0.6f));
	Clear(f, { 1, 2 });

	JoinAs(f, 3, "Carol");
	std::map<std::uint32_t, float> healths;
	std::map<std::uint32_t, float> maxima;
	for (const auto& health : Decoded(Received(f, 3), MT::kActorHealth, Protocol::DecodeActorHealth)) {
		healths[health.refId] = health.health;
		maxima[health.refId] = health.maximum;
	}
	CHECK((healths == std::map<std::uint32_t, float>{ { NPC, 0.4f }, { NPC2, 0.6f } }));
	CHECK((maxima == std::map<std::uint32_t, float>{ { NPC, 370.0f }, { NPC2, 0.0f } }));
}

TEST("server world: health kept for joiners follows the NPC's runner: two runners, a takeover, a healed NPC, a release and a runner who leaves")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	f.fake->Deliver(2, Claim(NPC2));
	f.fake->Deliver(1, Health(NPC, 0.4f));
	f.fake->Deliver(2, Health(NPC2, 0.7f));
	Clear(f, { 1, 2 });

	// Two runners: a joiner hears both; each runner, after a load, only the other's.
	JoinAs(f, 3, "Carol");
	CHECK((HealthsSent(f, 3) == std::map<std::uint32_t, float>{ { NPC, 0.4f }, { NPC2, 0.7f } }));
	f.fake->Deliver(2, Protocol::Encode(Protocol::WorldRequest{ 12345, 0 }));
	CHECK((HealthsSent(f, 2) == std::map<std::uint32_t, float>{ { NPC, 0.4f } }));

	// Bob takes Alice's NPC over with a hit; her game's report on its way is not the session's word (nor kept), his is.
	f.Advance(5100ms);  // TAKEOVER_COOLDOWN
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	REQUIRE(HasOwner(Owners(Received(f, 1)), NPC, bob));
	f.fake->Deliver(1, Health(NPC, 0.9f));
	f.fake->Deliver(1, Protocol::Encode(Protocol::WorldRequest{ 12345, 0 }));
	CHECK((HealthsSent(f, 1) == std::map<std::uint32_t, float>{ { NPC, 0.4f }, { NPC2, 0.7f } }));
	f.fake->Deliver(2, Health(NPC, 0.3f));
	// It heals back to full in Bob's game: a joiner whose save has it hurt is told it is whole.
	f.fake->Deliver(2, Health(NPC2, 1.0f));
	f.fake->Deliver(1, Protocol::Encode(Protocol::WorldRequest{ 12345, 0 }));
	CHECK((HealthsSent(f, 1) == std::map<std::uint32_t, float>{ { NPC, 0.3f }, { NPC2, 1.0f } }));

	// Bob's game lets NPC2 go (its cell unloaded): whoever runs it next reports its own reading. (Carol loads: Alice has
	// asked for the world as often as the server allows.)
	f.fake->Deliver(2, Release(NPC2));
	Clear(f, { 3 });
	f.fake->Deliver(3, Protocol::Encode(Protocol::WorldRequest{ 12345, 0 }));
	CHECK((HealthsSent(f, 3) == std::map<std::uint32_t, float>{ { NPC, 0.3f } }));

	// Bob leaves: his NPCs are nobody's, and nothing of theirs is kept.
	f.fake->Drop(2);
	JoinAs(f, 4, "Dave");
	CHECK(HealthsSent(f, 4).empty());
	(void)alice;
}

TEST("server world: a companion goes to its player, but not away from another's companion")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	f.fake->Deliver(1, Claim(NPC2));
	Clear(f, { 1, 2 });

	// A companion claim takes it at once, cooldown or not.
	f.fake->Deliver(2, Claim(NPC, Reason::kCompanion));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
	Clear(f, { 2 });

	// ...but not from someone it's a companion of.
	f.fake->Deliver(1, Claim(NPC, Reason::kCompanion));
	f.fake->Deliver(1, Claim(NPC, Reason::kInteract));
	CHECK(Owners(Received(f, 2)).empty());
	const auto toAlice = Owners(Received(f, 1));
	CHECK(!toAlice.empty() && std::ranges::all_of(toAlice, [&](const auto& a_owner) { return a_owner.playerId == bob; }));

	// The owner's own companion claim upgrades its hold.
	f.fake->Deliver(1, Claim(NPC2, Reason::kCompanion));
	CHECK(Owners(Received(f, 1)).empty());
	f.fake->Deliver(2, Claim(NPC2, Reason::kCompanion));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC2, alice));
	CHECK(Owners(Received(f, 1)).empty());
}

TEST("server world: only the owner can release an NPC")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2 });

	f.fake->Deliver(2, Release(NPC));
	CHECK(Owners(Received(f, 1)).empty());

	f.fake->Deliver(1, Release(NPC));
	const auto toBob = Owners(Received(f, 2));
	CHECK(toBob.size() == 1);
	CHECK(HasOwner(toBob, NPC, 0));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, 0));

	// Free again: the next claim gets it.
	f.fake->Deliver(2, Claim(NPC));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, bob));
	CHECK(!HasOwner(Owners(Received(f, 2)), NPC, alice));
}

TEST("server world: runtime references and the player can't be claimed")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	Clear(f, { 1 });
	f.fake->Deliver(1, Claim(std::vector<Protocol::ActorClaim>{ { RUNTIME, Reason::kUnowned }, { Protocol::PLAYER_REF_ID, Reason::kCompanion }, { 0, Reason::kUnowned } }));
	CHECK(Owners(Received(f, 1)).empty());
}

TEST("server world: a newcomer is told who runs which NPC")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	// More than one packet's worth.
	std::vector<Protocol::ActorClaim> claims;
	for (std::uint32_t i = 0; i < Protocol::MAX_ACTORS_PER_PACKET; ++i) {
		claims.push_back({ 0x00100000 + i, Reason::kUnowned });
	}
	f.fake->Deliver(1, Claim(claims));
	f.fake->Deliver(2, Claim(NPC));
	f.fake->Deliver(2, Claim(NPC2));

	JoinAs(f, 3, "Carol");
	const auto packets = Received(f, 3);
	CHECK(Count(packets, MT::kActorOwners) == 2);
	const auto owners = Owners(packets);
	CHECK(owners.size() == Protocol::MAX_ACTORS_PER_PACKET + 2);
	CHECK(HasOwner(owners, 0x00100000, alice));
	CHECK(HasOwner(owners, 0x00100000 + Protocol::MAX_ACTORS_PER_PACKET - 1, alice));
	CHECK(HasOwner(owners, NPC, bob));
	CHECK(HasOwner(owners, NPC2, bob));
}

TEST("server world: an owner who leaves frees their NPCs for everyone")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	f.fake->Deliver(1, Claim(NPC));
	f.fake->Deliver(1, Claim(NPC2));
	f.fake->Deliver(2, Claim(NPC3));
	Clear(f, { 1, 2, 3 });

	f.fake->Drop(1);
	for (const PeerId peer : { 2, 3 }) {
		const auto packets = Received(f, peer);
		CHECK(Count(packets, MT::kPlayerLeft) == 1);
		const auto owners = Owners(packets);
		CHECK(owners.size() == 2);
		CHECK(HasOwner(owners, NPC, 0));
		CHECK(HasOwner(owners, NPC2, 0));
	}

	JoinAs(f, 4, "Dave");
	const auto owners = Owners(Received(f, 4));
	CHECK(owners.size() == 1);
	CHECK(!HasOwner(owners, NPC, alice));
	CHECK(HasOwner(owners, NPC3, bob));
}

TEST("server world: rejoining frees the old connection's NPCs")
{
	Fixture    f;
	const auto bob = JoinAs(f, 1, "Bob", 0xB0B);
	const auto alice = JoinAs(f, 2, "Alice", 0xA11CE);
	f.fake->Deliver(2, Claim(NPC));
	f.fake->Deliver(1, Claim(NPC2));
	Clear(f, { 1, 2 });

	// Alice's game restarted before the old connection timed out.
	const auto again = JoinAs(f, 3, "Alice", 0xA11CE);
	CHECK(again == alice);
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, 0));
	const auto owners = Owners(Received(f, 3));
	CHECK(!HasOwner(owners, NPC, alice));
	CHECK(HasOwner(owners, NPC2, bob));

	// The new connection can run it again.
	f.fake->Deliver(3, Claim(NPC));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, alice));
}

TEST("server world: hello again on the same connection frees that player's NPCs")
{
	Fixture f;
	JoinAs(f, 1, "Bob", 0xB0B);
	JoinAs(f, 2, "Alice", 0xA11CE);
	f.fake->Deliver(2, Claim(NPC));
	Clear(f, { 1, 2 });

	f.fake->Deliver(2, Protocol::Encode(Fixture::MakeHello("Alice", 0xA11CE)));
	REQUIRE(f.fake->WaitFor(2, Type(MT::kWelcome)));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, 0));
}

TEST("server world: NPC positions are relayed only from their owner")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Positions({ NPC, NPC2 }));  // NPC2: nobody's
	const auto relayed = Decoded(Received(f, 2), MT::kActorStatesRelay, [](auto a_data) { return Protocol::DecodeActorStates(a_data); });
	REQUIRE(relayed.size() == 1);
	REQUIRE(relayed[0].size() == 1);
	CHECK(relayed[0][0].refId == NPC);
	CHECK(relayed[0][0].x == 1.0f);
	CHECK(Count(Received(f, 1), MT::kActorStatesRelay) == 0);

	// Bob's view of Alice's NPC doesn't count; nothing left means nothing sent.
	f.fake->Deliver(2, Positions({ NPC }));
	f.fake->Deliver(1, Positions({ NPC2 }));
	CHECK(Count(Received(f, 1), MT::kActorStatesRelay) == 0);
	CHECK(Count(Received(f, 2), MT::kActorStatesRelay) == 0);
}

TEST("server world: NPC position batches are capped per second")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Claim(NPC));
	for (int i = 0; i < 130; ++i) {
		f.fake->Deliver(1, Positions({ NPC }));
	}
	CHECK(Count(Received(f, 2), MT::kActorStatesRelay) == 120);  // MAX_ACTOR_BATCHES_PER_SECOND
}

TEST("server world: NPC ownership is capped per player")
{
	constexpr std::size_t CAP = 2 * Protocol::MAX_OWNED_PER_PLAYER;  // two players
	constexpr std::size_t PACKETS = (CAP + Protocol::MAX_ACTORS_PER_PACKET - 1) / Protocol::MAX_ACTORS_PER_PACKET + 2;
	Fixture               f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	// Two players, so neither goes over 500 events a second.
	std::vector<std::pair<PeerId, std::vector<std::uint8_t>>> packets;
	std::uint32_t                                            ref = 0x00100000;
	for (std::size_t p = 0; p < PACKETS; ++p) {
		std::vector<Protocol::ActorClaim> claims;
		for (std::size_t i = 0; i < Protocol::MAX_ACTORS_PER_PACKET; ++i) {
			claims.push_back({ ref++, Reason::kUnowned });
		}
		packets.emplace_back(static_cast<PeerId>(1 + p % 2), Claim(claims));
	}
	// Every packet up to the cap is granted in one of its own; the last two, over it, are answered with none.
	const auto watched = Burst(f, packets, { 1, 2 }, 1, MT::kActorOwners, PACKETS - 2);
	std::this_thread::sleep_for(200ms);
	auto all = watched;
	std::ranges::move(Received(f, 1), std::back_inserter(all));
	Clear(f, { 2 });
	CHECK(Owners(all).size() == CAP);

	// Full: a new NPC isn't granted, not even as a companion.
	f.fake->Deliver(1, Claim(0x00F00000, Reason::kCompanion));
	CHECK(Owners(Received(f, 1)).empty());

	// A death makes room for its runner.
	f.fake->Deliver(1, Death(0x00100000));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Claim(0x00F00000));
	CHECK(Owners(Received(f, 2)).size() == 1);
}

// ---- hits -------------------------------------------------------------------------------

TEST("server world: an NPC's hit reaches its victim as damage from the reporter")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	f.fake->Deliver(1, Claim(NPC));  // Alice's game runs it
	Together(f, { 1, 2, 3 });
	Clear(f, { 1, 2, 3 });

	f.fake->Deliver(1, Hit(bob, 12.5f, false, NPC));
	const auto damage = Decoded(Received(f, 2), MT::kPlayerDamaged, Protocol::DecodePlayerHit);
	REQUIRE(damage.size() == 1);
	CHECK(damage[0].playerId == alice);
	CHECK(damage[0].damage == 12.5f);
	CHECK(!damage[0].byPlayer);
	CHECK(damage[0].attacker == NPC);
	CHECK(Count(Received(f, 1), MT::kPlayerDamaged) == 0);
	CHECK(Count(Received(f, 3), MT::kPlayerDamaged) == 0);
}

TEST("server world: hits by players only count with friendly fire")
{
	{
		Fixture    f;
		JoinAs(f, 1, "Alice");
		const auto bob = JoinAs(f, 2, "Bob");
		Together(f, { 1, 2 });
		Clear(f, { 1, 2 });
		f.fake->Deliver(1, Hit(bob, 10.0f, true, 0));
		CHECK(Count(Received(f, 2), MT::kPlayerDamaged) == 0);
	}
	{
		Server::Options options;
		options.friendlyFire = true;
		Fixture    f{ options };
		const auto alice = JoinAs(f, 1, "Alice");
		const auto bob = JoinAs(f, 2, "Bob");
		Together(f, { 1, 2 });
		Clear(f, { 1, 2 });
		f.fake->Deliver(1, Hit(bob, 10.0f, true, 0));
		const auto damage = Decoded(Received(f, 2), MT::kPlayerDamaged, Protocol::DecodePlayerHit);
		REQUIRE(damage.size() == 1);
		CHECK(damage[0].playerId == alice);
		CHECK(damage[0].byPlayer);
	}
}

TEST("server world: hits on unknown players or yourself are dropped")
{
	Server::Options options;
	options.friendlyFire = true;
	Fixture    f{ options };
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Hit(alice, 10.0f, false, NPC));
	f.fake->Deliver(1, Hit(alice, 10.0f, true, 0));
	f.fake->Deliver(1, Hit(4242, 10.0f, false, NPC));
	f.fake->Deliver(1, Hit(0, 10.0f, false, NPC));
	CHECK(Count(Received(f, 1), MT::kPlayerDamaged) == 0);
	CHECK(Count(Received(f, 2), MT::kPlayerDamaged) == 0);
}

TEST("server world: a revive reaches the downed player with the helper's ID")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Together(f, { 1, 2, 3 });
	Protocol::PlayerStatus down;
	down.downed = true;
	f.fake->Deliver(2, Protocol::Encode(down, MT::kReportStatus));  // Bob's game: he is down
	Clear(f, { 1, 2, 3 });

	f.fake->Deliver(1, Protocol::Encode(Protocol::Revive{ bob }, MT::kRevive));
	f.fake->Deliver(1, Protocol::Encode(Protocol::Revive{ alice }, MT::kRevive));
	const auto revived = Decoded(Received(f, 2), MT::kRevived, Protocol::DecodeRevive);
	REQUIRE(revived.size() == 1);
	CHECK(revived[0].playerId == alice);
	CHECK(Count(Received(f, 1), MT::kRevived) == 0);
	CHECK(Count(Received(f, 3), MT::kRevived) == 0);
}

TEST("server world: a hit on a player is relayed only from a game near them, or near where they just went through a door")
{
	Server::Options options;
	options.friendlyFire = true;
	Fixture    f{ options };
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	const auto mallory = JoinAs(f, 3, "Mallory");
	f.HoldClock();
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, 1500.0f, 0.0f));
	f.fake->Deliver(3, StateAt(1, -90000.0f, 40000.0f));  // across the map
	f.fake->Deliver(1, Claim(NPC));  // Alice's game runs it
	Clear(f, { 1, 2, 3 });

	// From across the map: a modified game naming an NPC, or its own gun, to hurt Bob wherever he is. Logged once.
	f.fake->Deliver(3, Hit(bob, 100.0f, false, NPC));
	f.fake->Deliver(3, Hit(bob, 100.0f, true, 0));
	f.fake->Deliver(3, Hit(alice, 100.0f, false, NPC2));
	// Alice's game, beside him: an NPC it runs hit his stand-in there.
	f.fake->Deliver(1, Hit(bob, 12.5f, false, NPC));
	const auto damage = Decoded(Received(f, 2), MT::kPlayerDamaged, Protocol::DecodePlayerHit);
	REQUIRE(damage.size() == 1);
	CHECK(damage[0].playerId == alice);
	CHECK(Count(Received(f, 1), MT::kPlayerDamaged) == 0);
	CHECK(f.LoggedSoon(std::format("refused player {}'s hit far from its victim", mallory)));
	CHECK(f.LoggedTimes(std::format("refused player {}'s hit far from its victim", mallory)) == 1);

	// Bob goes through a door into an interior as the raider's blow lands in Alice's game: still his.
	f.fake->Deliver(2, StateAt(2, 100.0f, 50.0f, 0.0f, 0x0001F00D));
	f.fake->Deliver(1, Hit(bob, 7.0f, false, NPC));
	CHECK(Count(Received(f, 2), MT::kPlayerDamaged) == 1);
	// And long after, with Alice still outside, no more.
	f.Advance(31s);
	f.fake->Deliver(1, Hit(bob, 7.0f, false, NPC));
	CHECK(Count(Received(f, 2), MT::kPlayerDamaged) == 0);
}

TEST("server world: a help-up reaches only a player whose game says they are down, from a friend beside them")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	const auto mallory = JoinAs(f, 3, "Mallory");
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, 200.0f, 0.0f));
	f.fake->Deliver(3, StateAt(1, 40000.0f, 0.0f));
	Clear(f, { 1, 2, 3 });
	const auto down = [&](bool a_down) {
		Protocol::PlayerStatus status;
		status.health = a_down ? 0 : 60;
		status.downed = a_down;
		f.fake->Deliver(2, Protocol::Encode(status, MT::kReportStatus));
	};

	// Bob is up: nobody helps him up, and none of his revives is used.
	down(false);
	f.fake->Deliver(1, Protocol::Encode(Protocol::Revive{ bob }, MT::kRevive));
	CHECK(Count(Received(f, 2), MT::kRevived) == 0);
	CHECK(f.LoggedSoon(std::format("refused player {}'s help-up of a player who isn't down", alice)));

	// Down: Mallory, across the map, can't use up his revives; Alice beside him helps him up.
	down(true);
	f.fake->Deliver(3, Protocol::Encode(Protocol::Revive{ bob }, MT::kRevive));
	f.fake->Deliver(1, Protocol::Encode(Protocol::Revive{ bob }, MT::kRevive));
	const auto revived = Decoded(Received(f, 2), MT::kRevived, Protocol::DecodeRevive);
	REQUIRE(revived.size() == 1);
	CHECK(revived[0].playerId == alice);
	CHECK(f.LoggedSoon(std::format("refused player {}'s help-up from far away", mallory)));
}

TEST("server world: a friend aboard the same flight helps up a player whose own game flies it thousands of units away")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, StateAt(1, 401.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, -7290.0f, 0.0f));
	const auto rides = [&](PeerId a_key, std::uint32_t a_vehicle, std::uint16_t a_alias, Protocol::RideSeat a_seat) {
		Protocol::Ride ride;
		ride.seat = a_seat;
		if (a_seat != Protocol::RideSeat::kNone) {
			ride.vehicle = a_vehicle, ride.quest = 0x05D3DE, ride.alias = a_alias;
		}
		f.fake->Deliver(a_key, Protocol::Encode(ride, MT::kReportRide));
	};
	Protocol::PlayerStatus status;
	status.downed = true;
	f.fake->Deliver(2, Protocol::Encode(status, MT::kReportStatus));
	const auto helped = [&] {
		Clear(f, { 1, 2 });
		f.fake->Deliver(1, Protocol::Encode(Protocol::Revive{ bob }, MT::kRevive));
		return Count(Received(f, 2), MT::kRevived);
	};

	CHECK(helped() == 0);  // no ride told: far apart
	rides(2, 0xFFB07102, 7, Protocol::RideSeat::kPassenger);
	CHECK(helped() == 0);  // only one of them rides
	rides(1, 0xFFB07101, 8, Protocol::RideSeat::kGunner);
	CHECK(helped() == 0);  // another flight
	rides(1, 0xFFB07101, 7, Protocol::RideSeat::kGunner);
	CHECK(helped() == 1);  // the same flight, each in their own game's bird
	rides(1, 0, 0, Protocol::RideSeat::kNone);
	CHECK(helped() == 0);  // got off
	CHECK(f.LoggedSoon(std::format("refused player {}'s help-up from far away", alice)));
}

TEST("server world: a death another player reports is believed only near them, and near where another game ran the NPC")
{
	Fixture    f;
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	const auto mallory = JoinAs(f, 3, "Mallory");
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, 300.0f, 0.0f));
	f.fake->Deliver(3, StateAt(1, -90000.0f, 40000.0f));  // across the map
	// Alice's game runs a vendor and a raider beside her, and says where they stand.
	f.fake->Deliver(1, Claim({ { NPC, Reason::kUnowned }, { NPC2, Reason::kUnowned } }));
	std::vector<Protocol::ActorState> states(2);
	states[0].refId = NPC, states[0].worldspace = 0x3C, states[0].x = 500.0f;
	states[1].refId = NPC2, states[1].worldspace = 0x3C, states[1].x = 800.0f;
	f.fake->Deliver(1, Protocol::Encode(states, MT::kActorStates));
	Clear(f, { 1, 2, 3 });

	// Mallory says she fights the vendor (her claim is refused, far from where Alice's game has it, but her damage report
	// notes her fighting it) and killed it, where she stands and then where it stands: neither is believed.
	f.fake->Deliver(3, Claim(NPC, Reason::kInteract));
	f.fake->Deliver(3, Damage(NPC, 0.2f));
	f.fake->Deliver(3, DeathAt(NPC, true, -90000.0f));
	f.fake->Deliver(3, DeathAt(NPC, true, 500.0f));
	f.fake->Deliver(3, Death(NPC));
	// Of an NPC nobody runs, a corpse far from her is not believed either.
	f.fake->Deliver(3, DeathAt(NPC3, true, 500.0f));
	CHECK(Count(Received(f, 1), MT::kActorDied) == 0);
	CHECK(f.LoggedSoon(std::format("refused player {}'s death far from them", mallory)));
	CHECK(f.LoggedTimes(std::format("refused player {}'s death far from where it was", mallory)) == 1);
	CHECK(f.LoggedTimes(std::format("refused player {}'s death far from them", mallory)) == 1);

	// Bob, beside Alice, fights the raider and kills it: his kill, everywhere.
	f.fake->Deliver(2, Claim(NPC2, Reason::kInteract));
	f.fake->Deliver(2, DeathAt(NPC2, true, 820.0f));
	const auto died = Decoded(Received(f, 1), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(died.size() == 1);
	CHECK(died[0].refId == NPC2);
	CHECK(died[0].playerId == bob);
	// A script's kill of an NPC no game ran, with no 3D to place it: nothing to judge it by, believed as before.
	f.fake->Deliver(3, Death(NPC3, false));
	CHECK(Count(Received(f, 1), MT::kActorDied) == 1);
}

// ---- relays -----------------------------------------------------------------------------

TEST("server world: shots are relayed with the shooter's ID, NPC shots only from its owner")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Protocol::Encode(Protocol::Shot{ 999, 0 }, MT::kReportShot));
	f.fake->Deliver(1, Protocol::Encode(Protocol::Shot{ 999, NPC }, MT::kReportShot));
	f.fake->Deliver(1, Protocol::Encode(Protocol::Shot{ 999, NPC2 }, MT::kReportShot));  // nobody's
	const auto shots = Decoded(Received(f, 2), MT::kShotFired, Protocol::DecodeShot);
	REQUIRE(shots.size() == 2);
	CHECK(shots[0].playerId == alice);
	CHECK(shots[0].refId == 0);
	CHECK(shots[1].playerId == alice);
	CHECK(shots[1].refId == NPC);
	CHECK(Count(Received(f, 1), MT::kShotFired) == 0);

	f.fake->Deliver(2, Protocol::Encode(Protocol::Shot{ 0, NPC }, MT::kReportShot));  // Alice's NPC
	CHECK(Count(Received(f, 1), MT::kShotFired) == 0);
}

TEST("server world: a shot is relayed with the shooter's gun sound")
{
	// Each game's copy of a gun lacks the shooter's mods, so only the shooter's game knows which
	// sound it makes (a semi-automatic pistol's single shot, not an automatic receiver's loop).
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Protocol::Encode(Protocol::Shot{ 0, 0, Protocol::ShotAction::kShot, 0x0012A3B4 }, MT::kReportShot));
	f.fake->Deliver(1, Protocol::Encode(Protocol::Shot{ 0, NPC, Protocol::ShotAction::kShot, 0x0004F00D }, MT::kReportShot));
	f.fake->Deliver(1, Protocol::Encode(Protocol::Shot{ 0, 0 }, MT::kReportShot));
	const auto shots = Decoded(Received(f, 2), MT::kShotFired, Protocol::DecodeShot);
	REQUIRE(shots.size() == 3);
	CHECK(shots[0].sound == 0x0012A3B4);
	CHECK(shots[1].refId == NPC);
	CHECK(shots[1].sound == 0x0004F00D);
	CHECK(shots[2].sound == 0);
}

TEST("server world: shots are capped per second")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	for (int i = 0; i < 70; ++i) {
		f.fake->Deliver(1, Protocol::Encode(Protocol::Shot{ 0, 0 }, MT::kReportShot));
	}
	CHECK(Count(Received(f, 2), MT::kShotFired) == 60);  // MAX_SHOTS_PER_SECOND
}

TEST("server world: lines are relayed with the speaker's player ID")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Protocol::Encode(Protocol::Line{ 999, NPC, "Hello there" }, MT::kReportLine));
	const auto lines = Decoded(Received(f, 2), MT::kLineSpoken, Protocol::DecodeLine);
	REQUIRE(lines.size() == 1);
	CHECK(lines[0].playerId == alice);
	CHECK(lines[0].speaker == NPC);
	CHECK(lines[0].text == "Hello there");
	CHECK(Count(Received(f, 1), MT::kLineSpoken) == 0);
}

TEST("server world: voice is relayed with the speaker's player ID")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Protocol::Encode(Protocol::VoiceData{ 999, { 1, 2, 3 } }, MT::kVoice));
	const auto voice = Decoded(Received(f, 2), MT::kVoiceRelay, Protocol::DecodeVoice);
	REQUIRE(voice.size() == 1);
	CHECK(voice[0].playerId == alice);
	CHECK((voice[0].data == std::vector<std::uint8_t>{ 1, 2, 3 }));
	CHECK(Count(Received(f, 1), MT::kVoiceRelay) == 0);
}

TEST("server world: pings are relayed with the pinger's player ID")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Protocol::Encode(Protocol::Ping{ 999, 0, 0x3C, 1.0f, 2.0f, 3.0f }, MT::kPing));
	const auto pings = Decoded(Received(f, 2), MT::kPinged, Protocol::DecodePing);
	REQUIRE(pings.size() == 1);
	CHECK(pings[0].playerId == alice);
	CHECK(pings[0].worldspace == 0x3C);
	CHECK(pings[0].y == 2.0f);
	CHECK(Count(Received(f, 1), MT::kPinged) == 0);
}

TEST("server world: only new map markers are relayed, and late joiners get them all")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Together(f, { 1, 2 });
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Markers({ { 0x00A00001, 1 }, { 0x00A00002, 3 } }));
	auto found = Decoded(Received(f, 2), MT::kMarkersFound, Protocol::DecodeMarkers);
	REQUIRE(found.size() == 1);
	CHECK(found[0].playerId == alice);
	CHECK(found[0].markers.size() == 2);
	CHECK(Count(Received(f, 1), MT::kMarkersFound) == 0);

	// Known already: nothing. A new flag: passed on, merged with what's known.
	f.fake->Deliver(2, Markers({ { 0x00A00001, 1 }, { 0x00A00002, 2 } }));
	CHECK(Count(Received(f, 1), MT::kMarkersFound) == 0);
	f.fake->Deliver(2, Markers({ { 0x00A00001, 2 } }));
	found = Decoded(Received(f, 1), MT::kMarkersFound, Protocol::DecodeMarkers);
	REQUIRE(found.size() == 1);
	REQUIRE(found[0].markers.size() == 1);
	CHECK(found[0].markers[0].refId == 0x00A00001);
	CHECK(found[0].markers[0].flags == 3);

	JoinAs(f, 3, "Carol");
	found = Decoded(Received(f, 3), MT::kMarkersFound, Protocol::DecodeMarkers);
	REQUIRE(found.size() == 1);
	CHECK(found[0].playerId == 0);
	REQUIRE(found[0].markers.size() == 2);
	CHECK(found[0].markers[0].flags == 3);
	CHECK(found[0].markers[1].flags == 3);
}

// The host's game has no marker budget, so only the session's room stops it.
TEST("server world: map markers are capped at MAX_SESSION_MARKERS")
{
	constexpr std::size_t     PACKETS = Protocol::MAX_SESSION_MARKERS / Protocol::MAX_MARKERS_PER_PACKET + 2;
	constexpr std::uint64_t   HOST = 0x4242;
	Server::Options           options;
	options.hostIdentity = HOST;
	Fixture f{ options };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", HOST);
	JoinAs(f, 2, "Bob");
	Together(f, { 1, 2 });
	Clear(f, { 1, 2 });

	std::uint32_t ref = 0x00A00000;
	for (std::size_t p = 0; p < PACKETS; ++p) {
		std::vector<Protocol::MapMarker> markers;
		for (std::size_t i = 0; i < Protocol::MAX_MARKERS_PER_PACKET; ++i) {
			markers.push_back({ ref++, 1 });
		}
		f.fake->Deliver(1, Markers(std::move(markers)));
	}
	std::size_t relayed = 0;
	for (const auto& found : Decoded(Received(f, 2), MT::kMarkersFound, Protocol::DecodeMarkers)) {
		relayed += found.markers.size();
	}
	CHECK(relayed == Protocol::MAX_SESSION_MARKERS);

	// Known ones still gain flags; new ones are ignored.
	f.fake->Deliver(1, Markers({ { 0x00A00000, 2 }, { 0x00F00000, 3 } }));
	const auto found = Decoded(Received(f, 2), MT::kMarkersFound, Protocol::DecodeMarkers);
	REQUIRE(found.size() == 1);
	REQUIRE(found[0].markers.size() == 1);
	CHECK(found[0].markers[0].refId == 0x00A00000);

	JoinAs(f, 3, "Carol");
	const auto caughtUp = Decoded(Received(f, 3), MT::kMarkersFound, Protocol::DecodeMarkers);
	CHECK(caughtUp.size() == (Protocol::MAX_SESSION_MARKERS + Protocol::MAX_MARKERS_PER_PACKET - 1) / Protocol::MAX_MARKERS_PER_PACKET);
	std::size_t total = 0;
	for (const auto& batch : caughtUp) {
		CHECK(batch.playerId == 0);
		total += batch.markers.size();
	}
	CHECK(total == Protocol::MAX_SESSION_MARKERS);
}

TEST("server world: map markers from a game that hasn't said where it is are refused")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Together(f, { 2 });
	Clear(f, { 1, 2 });

	// Welcomed, but no state yet (still loading in): nothing kept, nothing passed on.
	f.fake->Deliver(1, Markers({ { 0x00A00001, 3 } }));
	CHECK(Count(Received(f, 2), MT::kMarkersFound) == 0);
	CHECK(f.LoggedSoon(std::format("refused player {}'s map markers before their game said where they are", alice)));

	// In the world: the same report is taken.
	Together(f, { 1 });
	f.fake->Deliver(1, Markers({ { 0x00A00001, 3 } }));
	const auto found = Decoded(Received(f, 2), MT::kMarkersFound, Protocol::DecodeMarkers);
	REQUIRE(found.size() == 1);
	CHECK(found[0].playerId == alice);
	REQUIRE(found[0].markers.size() == 1);
	CHECK(found[0].markers[0].refId == 0x00A00001);
}

TEST("server world: map markers of a plugin the session doesn't have are refused")
{
	Fixture f;
	auto    hello = Fixture::MakeHello("Alice");
	hello.plugins = Protocol::ComparedLoadOrder({ "Fallout4.esm", "DLCCoast.esm" }, { "Light.esl" });
	const auto welcome = f.Join(1, hello);
	REQUIRE(welcome);
	const auto alice = welcome->playerId;
	JoinAs(f, 2, "Bob");
	Together(f, { 1, 2 });
	Clear(f, { 1, 2 });

	// Fallout4.esm's, DLCCoast.esm's and the light plugin's are; a third full plugin's and a second light one's aren't.
	f.fake->Deliver(1, Markers({ { 0x00A00001, 3 }, { 0x01A00001, 3 }, { 0xFE000801, 3 }, { 0x02A00001, 3 }, { 0xFE001801, 3 } }));
	const auto found = Decoded(Received(f, 2), MT::kMarkersFound, Protocol::DecodeMarkers);
	REQUIRE(found.size() == 1);
	REQUIRE(found[0].markers.size() == 3);
	CHECK(found[0].markers[0].refId == 0x00A00001);
	CHECK(found[0].markers[1].refId == 0x01A00001);
	CHECK(found[0].markers[2].refId == 0xFE000801);
	CHECK(f.LoggedSoon(std::format("refused player {}'s map marker of a plugin the session doesn't have", alice)));

	// Nor are they kept for a late joiner.
	JoinAs(f, 3, "Carol");
	CHECK(MarkersIn(Received(f, 3)) == 3);
}

TEST("server world: a joiner's new map markers go at play's pace, the host's and the known ones cost nothing")
{
	constexpr std::uint64_t HOST = 0x4242;
	Server::Options         options;
	options.hostIdentity = HOST;
	Fixture f{ options };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", HOST);
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Together(f, { 1, 2, 3 });
	Clear(f, { 1, 2, 3 });
	f.HoldClock();

	// The host's game: all of a full report, and again.
	f.fake->Deliver(1, MarkerRun(0x00B00000, Protocol::MAX_MARKERS_PER_PACKET));
	f.fake->Deliver(1, MarkerRun(0x00B10000, Protocol::MAX_MARKERS_PER_PACKET));
	CHECK(MarkersIn(Received(f, 3)) == 2 * Protocol::MAX_MARKERS_PER_PACKET);

	// Bob's: the burst at once, the rest of the report refused.
	f.fake->Deliver(2, MarkerRun(0x00A00000, 100));
	auto found = Decoded(Received(f, 3), MT::kMarkersFound, Protocol::DecodeMarkers);
	REQUIRE(found.size() == 1);
	CHECK(found[0].playerId == bob);
	REQUIRE(found[0].markers.size() == 64);
	CHECK(found[0].markers.back().refId == 0x00A00000 + 63);
	CHECK(f.LoggedSoon(std::format("refused player {}'s map markers past their budget", bob)));

	// What the session has costs nothing (the host's, his own again): nothing to pass on, nothing refused.
	f.fake->Deliver(2, MarkerRun(0x00B00000, 50));
	f.fake->Deliver(2, MarkerRun(0x00A00000, 64));
	CHECK(MarkersIn(Received(f, 3)) == 0);

	// Four seconds on: one more, of a place the session has or a new one.
	Sync(f, 2);
	f.Advance(4000ms);
	f.fake->Deliver(2, MarkerRun(0x00A00000 + 64, 2));
	found = Decoded(Received(f, 3), MT::kMarkersFound, Protocol::DecodeMarkers);
	REQUIRE(found.size() == 1);
	REQUIRE(found[0].markers.size() == 1);
	CHECK(found[0].markers[0].refId == 0x00A00000 + 64);

	// A new flag on a place the session has costs one too: refused while none is left, taken once one is.
	f.fake->Deliver(1, Markers({ { 0x00C00000, 1 } }));
	Sync(f, 1);
	f.fake->Deliver(2, Markers({ { 0x00C00000, 2 } }));
	found = Decoded(Received(f, 3), MT::kMarkersFound, Protocol::DecodeMarkers);
	REQUIRE(found.size() == 1);  // the host's alone
	REQUIRE(found[0].markers.size() == 1);
	CHECK(found[0].markers[0].flags == 1);
	Sync(f, 2);
	f.Advance(4000ms);
	f.fake->Deliver(2, Markers({ { 0x00C00000, 2 } }));
	found = Decoded(Received(f, 3), MT::kMarkersFound, Protocol::DecodeMarkers);
	REQUIRE(found.size() == 1);
	CHECK(found[0].playerId == bob);
	REQUIRE(found[0].markers.size() == 1);
	CHECK(found[0].markers[0].refId == 0x00C00000);
	CHECK(found[0].markers[0].flags == 3);
}

TEST("server world: a joiner adds at most their share of new map markers in a server's run, kept across a rejoin")
{
	constexpr std::uint64_t BOB = 0xB0B;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob", BOB);
	Together(f, { 1, 2 });
	Clear(f, { 1, 2 });
	f.HoldClock();

	// 64 at a time, the budget refilled in between: his share, then none.
	std::uint32_t ref = 0x00A00000;
	std::size_t   relayed = 0;
	for (std::size_t sent = 0; sent < Protocol::MAX_MARKERS_PER_PLAYER + 64; sent += 64) {
		f.fake->Deliver(2, MarkerRun(ref, 64));
		ref += 64;
		relayed += MarkersIn(Received(f, 1));
		Sync(f, 2);
		f.Advance(300s);
	}
	CHECK(relayed == Protocol::MAX_MARKERS_PER_PLAYER);
	CHECK(f.LoggedSoon(std::format("refused player {}'s map markers past their share", bob)));

	// A flag new to a place the session has isn't a new place: still taken.
	f.fake->Deliver(1, Markers({ { 0x00D00000, 1 } }));
	Sync(f, 1);
	f.fake->Deliver(2, Markers({ { 0x00D00000, 2 } }));
	CHECK(MarkersIn(Received(f, 1)) == 1);

	// Back as himself, on a new connection: the share is his still.
	f.fake->Drop(2);
	Sync(f, 1);
	f.Advance(300s);
	JoinAs(f, 4, "Bob", BOB);
	Together(f, { 4 });
	Clear(f, { 1, 4 });
	f.fake->Deliver(4, MarkerRun(ref, 10));
	CHECK(MarkersIn(Received(f, 1)) == 0);
}

TEST("server world: a newcomer sees the others' equipment and status")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	f.fake->Deliver(1, Protocol::Encode(Protocol::Equipment{ 999, { 0x1234, 0x5678 } }, MT::kEquipment));
	Protocol::PlayerStatus status;
	status.playerId = 999;
	status.health = 80;
	status.level = 12;
	f.fake->Deliver(1, Protocol::Encode(status, MT::kReportStatus));

	JoinAs(f, 2, "Bob");
	const auto packets = Received(f, 2);
	const auto equipment = Decoded(packets, MT::kPlayerEquipment, Protocol::DecodeEquipment);
	REQUIRE(equipment.size() == 1);
	CHECK(equipment[0].playerId == alice);
	CHECK((equipment[0].items == std::vector<std::uint32_t>{ 0x1234, 0x5678 }));
	const auto statuses = Decoded(packets, MT::kPlayerStatus, Protocol::DecodePlayerStatus);
	REQUIRE(statuses.size() == 1);
	CHECK(statuses[0].playerId == alice);
	CHECK(statuses[0].level == 12);
}

// ---- the session ------------------------------------------------------------------------

TEST("server world: the world outlives its players")
{
	Fixture    f;
	const auto first = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(first);
	f.fake->Deliver(1, Death(NPC));
	f.fake->Deliver(1, Stage(QUEST, 10));
	f.fake->Deliver(1, Claim(NPC2));
	Sync(f, 1);
	f.fake->Drop(1);

	const auto second = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(second);
	CHECK(second->sessionId == first->sessionId);
	const auto packets = Received(f, 2);
	const auto world = WorldStates(packets);
	REQUIRE(world.size() == 1);
	CHECK(world[0].deadActors == std::vector<std::uint32_t>{ NPC });
	CHECK(world[0].questStages.size() == 1);
	CHECK(Owners(packets).empty());  // Alice's NPC went with her
}

TEST("server world: a different load order starts a fresh world")
{
	Fixture    f;
	const auto first = f.Join(1, Fixture::MakeHello("Alice"));
	REQUIRE(first);
	f.fake->Deliver(1, Death(NPC));
	f.fake->Deliver(1, Container(CHEST, ITEM, 1));
	f.fake->Deliver(1, Pickup(ITEM));
	f.fake->Deliver(1, Door(DOOR, 1, 1));
	f.fake->Deliver(1, Stage(QUEST, 10));
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));  // in the world: its marker is kept
	f.fake->Deliver(1, Markers({ { 0x00A00001, 1 } }));
	Sync(f, 1);
	f.fake->Drop(1);

	auto hello = Fixture::MakeHello("Bob");
	hello.contentHash = 0x5678;
	hello.world = { first->sessionId, 1 };
	const auto second = f.Join(2, hello);
	REQUIRE(second);
	CHECK(second->sessionId != first->sessionId);
	const auto packets = Received(f, 2);
	CHECK(Count(packets, MT::kMarkersFound) == 0);
	const auto world = WorldStates(packets);
	REQUIRE(world.size() == 1);
	CHECK(world[0].deadActors.empty());
	CHECK(world[0].containerFirstIndex == 0);
	CHECK(world[0].containerChanges.empty());
	CHECK(world[0].pickedUp.empty());
	CHECK(world[0].refStates.empty());
	CHECK(world[0].questStages.empty());

	// The numbering starts over.
	f.fake->Deliver(2, Container(CHEST, ITEM, 1));
	const auto changes = Decoded(Received(f, 2), MT::kContainerChanged, Protocol::DecodeIndexedContainerChange);
	REQUIRE(changes.size() == 1);
	CHECK(changes[0].index == 0);
}

// ---- workshop building --------------------------------------------------------------------

namespace
{
	Protocol::WorkshopItem Wall(std::uint32_t a_ref, float a_x = 10.0f)
	{
		Protocol::WorkshopItem item;
		item.refId = a_ref;
		item.base = 0x0001F2A1;
		item.workshop = 0x000250FE;
		item.position[0] = a_x;
		item.rotation[2] = 1.5f;
		return item;
	}

	std::vector<std::uint8_t> Built(const Protocol::WorkshopItem& a_item)
	{
		return Protocol::Encode(a_item, MT::kReportWorkshopItem);
	}
}

TEST("server workshop: a placed object is relayed to the others with the builder's player ID")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	auto wall = Wall(0xFF001234);
	wall.playerId = 999;  // ignored
	f.fake->Deliver(1, Built(wall));
	const auto items = Decoded(Received(f, 2), MT::kWorkshopItem, Protocol::DecodeWorkshopItem);
	REQUIRE(items.size() == 1);
	CHECK(items[0].playerId == alice);
	CHECK(items[0].refId == 0xFF001234);
	CHECK(items[0].base == 0x0001F2A1);
	CHECK(items[0].position[0] == 10.0f);
	CHECK(Count(Received(f, 1), MT::kWorkshopItem) == 0);  // not echoed to the builder
}

TEST("server workshop: a late joiner gets everything built so far, moved objects once, scrapped ones not at all")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	f.fake->Deliver(1, Built(Wall(0xFF000001, 10.0f)));
	f.fake->Deliver(1, Built(Wall(0xFF000001, 20.0f)));  // moved
	f.fake->Deliver(1, Built(Wall(0xFF000002)));
	auto scrapped = Wall(0xFF000002);
	scrapped.op = Protocol::WorkshopOp::kScrapped;
	f.fake->Deliver(1, Built(scrapped));
	Clear(f, { 1 });

	JoinAs(f, 2, "Bob");
	const auto batches = Decoded(Received(f, 2), MT::kWorkshopItems, Protocol::DecodeWorkshopItems);
	REQUIRE(batches.size() == 1);
	const auto& items = batches[0];
	REQUIRE(items.size() == 1);
	CHECK(items[0].refId == 0xFF000001);
	CHECK(items[0].position[0] == 20.0f);
}

TEST("server workshop: scrapping a piece of the world itself is relayed, and kept for late joiners")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	auto junk = Wall(0x0001A2B3);
	junk.op = Protocol::WorkshopOp::kScrapped;
	f.fake->Deliver(1, Built(junk));
	const auto items = Decoded(Received(f, 2), MT::kWorkshopItem, Protocol::DecodeWorkshopItem);
	REQUIRE(items.size() == 1);
	CHECK(items[0].refId == 0x0001A2B3);
	CHECK(items[0].op == Protocol::WorkshopOp::kScrapped);
	Clear(f, { 1, 2 });

	JoinAs(f, 3, "Carol");
	const auto batches = Decoded(Received(f, 3), MT::kWorkshopItems, Protocol::DecodeWorkshopItems);
	REQUIRE(batches.size() == 1);
	REQUIRE(batches[0].size() == 1);
	CHECK(batches[0][0].refId == 0x0001A2B3);
	CHECK(batches[0][0].op == Protocol::WorkshopOp::kScrapped);
}

TEST("server workshop: a piece of the world reported scrapped again stays scrapped, and isn't relayed twice")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	// Alice's game reports the junk her save had scrapped, then again (it hosts again, or reconnects).
	auto junk = Wall(0x0001A2B3);
	junk.op = Protocol::WorkshopOp::kScrapped;
	f.fake->Deliver(1, Built(junk));
	f.fake->Deliver(1, Built(junk));
	CHECK(Decoded(Received(f, 2), MT::kWorkshopItem, Protocol::DecodeWorkshopItem).size() == 1);
	Clear(f, { 1, 2 });

	JoinAs(f, 3, "Carol");
	const auto batches = Decoded(Received(f, 3), MT::kWorkshopItems, Protocol::DecodeWorkshopItems);
	REQUIRE(batches.size() == 1);
	REQUIRE(batches[0].size() == 1);
	CHECK(batches[0][0].refId == 0x0001A2B3);
	CHECK(batches[0][0].op == Protocol::WorkshopOp::kScrapped);
}

TEST("server workshop: scrapping something nobody knew about is not relayed")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	auto scrapped = Wall(0xFF000009);
	scrapped.op = Protocol::WorkshopOp::kScrapped;
	f.fake->Deliver(1, Built(scrapped));
	CHECK(Count(Received(f, 2), MT::kWorkshopItem) == 0);
}

TEST("server workshop: a piece of the world moved and then scrapped reaches a late joiner scrapped")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Built(Wall(0x0001A2B3, 20.0f)));  // moved: Bob gets a copy where it went
	auto junk = Wall(0x0001A2B3, 20.0f);
	junk.op = Protocol::WorkshopOp::kScrapped;
	f.fake->Deliver(1, Built(junk));
	const auto items = Decoded(Received(f, 2), MT::kWorkshopItem, Protocol::DecodeWorkshopItem);
	REQUIRE(items.size() == 2);
	CHECK(items[1].op == Protocol::WorkshopOp::kScrapped);
	Clear(f, { 1, 2 });

	// Carol gets neither the copy nor the original.
	JoinAs(f, 3, "Carol");
	const auto batches = Decoded(Received(f, 3), MT::kWorkshopItems, Protocol::DecodeWorkshopItems);
	REQUIRE(batches.size() == 1);
	REQUIRE(batches[0].size() == 1);
	CHECK(batches[0][0].refId == 0x0001A2B3);
	CHECK(batches[0][0].op == Protocol::WorkshopOp::kScrapped);
}

// A friend who loads a save lost the copies their game had made since (they went with the world before
// the load), so the world request a load sends brings the building back too; but it shares the world
// state's budget, so a client can't make the host send its settlements over and over.
TEST("server workshop: a world request after a load sends everything the others built, but only a few times in a row")
{
	Server::Options options;
	options.worldStateRefill = std::chrono::seconds{ 600 };  // owed until the test moves the server clock past it (Advance), so a busy PC can't refill it early
	Fixture    f{ options };
	const auto alice = JoinAs(f, 1, "Alice");
	const auto welcome = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(welcome);
	f.fake->Deliver(1, Built(Wall(0xFF000001)));
	f.fake->Deliver(2, Built(Wall(0xFF00B0B1, 50.0f)));
	Clear(f, { 1, 2 });

	const auto batchesFor = [&](PeerId a_peer) {
		f.fake->Deliver(a_peer, Protocol::Encode(Protocol::WorldRequest{ welcome->sessionId, 0 }));
		return Decoded(Received(f, a_peer), MT::kWorkshopItems, Protocol::DecodeWorkshopItems);
	};
	auto batches = batchesFor(2);
	REQUIRE(batches.size() == 1);
	REQUIRE(batches[0].size() == 1);  // not Bob's own
	CHECK(batches[0][0].refId == 0xFF000001);
	CHECK(batches[0][0].playerId == alice);

	batches = batchesFor(1);
	REQUIRE(batches.size() == 1);
	REQUIRE(batches[0].size() == 1);
	CHECK(batches[0][0].refId == 0xFF00B0B1);

	CHECK(batchesFor(2).size() == 1);  // with his join, the third world state his budget holds
	// The next waits for his budget with the world state it goes with, and asking again meanwhile adds nothing.
	CHECK(batchesFor(2).empty());
	CHECK(batchesFor(2).empty());
	std::vector<std::vector<std::uint8_t>> later;
	f.Advance(601s);  // his budget refills
	REQUIRE(Await(f, 2, MT::kWorkshopItems, later));
	std::ranges::move(Received(f, 2), std::back_inserter(later));
	const auto owed = Decoded(later, MT::kWorkshopItems, Protocol::DecodeWorkshopItems);
	REQUIRE(owed.size() == 1);  // once, for both requests
	REQUIRE(owed[0].size() == 1);
	CHECK(owed[0][0].refId == 0xFF000001);
	CHECK(Count(later, MT::kWorldState) == 1);
}

TEST("server workshop: a friend who loads a save from another session, or from before they ever joined, still gets the session's building sent")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto welcome = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(welcome);
	f.fake->Deliver(1, Built(Wall(0xFF000001)));
	Clear(f, { 1, 2 });

	// The building went with the world his game had before the load, whatever session that save was
	// made in: the copies it holds are only found again when the building is sent.
	for (const auto session : { welcome->sessionId ^ std::uint64_t{ 0x5A5A5A5A }, std::uint64_t{ 0 } }) {
		f.fake->Deliver(2, Protocol::Encode(Protocol::WorldRequest{ session, 0 }));
		const auto batches = Decoded(Received(f, 2), MT::kWorkshopItems, Protocol::DecodeWorkshopItems);
		REQUIRE(batches.size() == 1);
		REQUIRE(batches[0].size() == 1);
		CHECK(batches[0][0].refId == 0xFF000001);
		CHECK(batches[0][0].playerId == alice);
	}
}

// A game that loads a save knows none of the others' radiant runs then: the others are told (kPlayerReloaded), so their
// games send their runs going again. Not over and over, for a game asking without pause.
TEST("server: a friend who loads a save has the others told, once in a while, so their games send their radiant runs again")
{
	Server::Options options;
	options.reloadToldEvery = std::chrono::seconds{ 600 };  // owed until the test moves the server clock past it (Advance)
	Fixture    f{ options };
	JoinAs(f, 1, "Alice");
	const auto welcome = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(welcome);
	Clear(f, { 1, 2 });

	f.fake->Deliver(2, Protocol::Encode(Protocol::WorldRequest{ welcome->sessionId, 0 }));
	CHECK(Count(Received(f, 2), MT::kPlayerReloaded) == 0);  // not Bob himself
	const auto told = Decoded(Received(f, 1), MT::kPlayerReloaded, Protocol::DecodePlayerReloaded);
	REQUIRE(told.size() == 1);
	CHECK(told[0].playerId == welcome->playerId);

	f.fake->Deliver(2, Protocol::Encode(Protocol::WorldRequest{ welcome->sessionId, 0 }));
	Received(f, 2);
	CHECK(Count(Received(f, 1), MT::kPlayerReloaded) == 0);  // asked again at once
	f.fake->Deliver(2, Protocol::Encode(Protocol::WorldRequest{ welcome->sessionId, 0 }));  // and once more
	Received(f, 2);
	CHECK(Count(Received(f, 1), MT::kPlayerReloaded) == 0);
	// Owed, it goes once the time is up: once for both (what the first load's told games resent went with the world).
	std::vector<std::vector<std::uint8_t>> later;
	f.Advance(601s);  // the time is up
	REQUIRE(Await(f, 1, MT::kPlayerReloaded, later));
	std::ranges::move(During(f, 1, std::chrono::milliseconds{ 600 }), std::back_inserter(later));
	CHECK(Count(later, MT::kPlayerReloaded) == 1);
	CHECK(Count(Received(f, 2), MT::kPlayerReloaded) == 0);
}

// ---- the saved session --------------------------------------------------------------------

TEST("server session file: the world survives a server restart with the same load order")
{
	const TempSessionFile file;
	const auto            path = file.path.string();
	Server::Options options;
	options.sessionFile = path;
	std::uint64_t firstSession = 0;
	{
		Fixture    f{ options };
		const auto alice = f.Join(1, Fixture::MakeHello("Alice", 0xA11CE));
		REQUIRE(alice);
		CHECK(alice->playerId == 1);
		firstSession = alice->sessionId;
		f.fake->Deliver(1, Death(NPC));
		f.fake->Deliver(1, Built(Wall(0xFF000001)));
		Clear(f, { 1 });
	}  // stopping saves

	{
		Fixture    f{ options };
		const auto bob = f.Join(2, Fixture::MakeHello("Bob"));
		REQUIRE(bob);
		CHECK(bob->sessionId == firstSession);  // the same session carries on
		CHECK(bob->playerId != 1);              // Alice's ID stays hers
		CHECK(f.Logged("loaded the saved session"));
		const auto received = Received(f, 2);
		const auto world = WorldStates(received);
		REQUIRE(world.size() == 1);
		CHECK((std::set<std::uint32_t>(world[0].deadActors.begin(), world[0].deadActors.end()) == std::set<std::uint32_t>{ NPC }));
		const auto batches = Decoded(received, MT::kWorkshopItems, Protocol::DecodeWorkshopItems);
		REQUIRE(batches.size() == 1);
		CHECK(batches[0].size() == 1);
		// Alice comes back as player 1, and is not sent her own wall.
		const auto again = f.Join(3, Fixture::MakeHello("Alice", 0xA11CE));
		REQUIRE(again);
		CHECK(again->playerId == 1);
		CHECK(Decoded(Received(f, 3), MT::kWorkshopItems, Protocol::DecodeWorkshopItems).empty());
	}

	{
		// A different load order starts fresh, as it would have mid-run.
		Fixture f{ options };
		auto    carol = Fixture::MakeHello("Carol");
		carol.contentHash = 0x9999;
		const auto welcome = f.Join(3, carol);
		REQUIRE(welcome);
		CHECK(welcome->sessionId != firstSession);
		CHECK(f.Logged("load order changed"));
		CHECK(WorldStates(Received(f, 3))[0].deadActors.empty());
	}
}

TEST("server session file: junk the host's save had scrapped, reported again after a restart, stays scrapped")
{
	const TempSessionFile file;
	const auto            path = file.path.string();
	Server::Options options;
	options.sessionFile = path;
	auto junk = Wall(0x0001A2B3);
	junk.op = Protocol::WorkshopOp::kScrapped;
	{
		Fixture f{ options };
		REQUIRE(f.Join(1, Fixture::MakeHello("Alice", 0xA11CE)));
		f.fake->Deliver(1, Built(junk));
	}  // stopping saves

	{
		Fixture f{ options };
		REQUIRE(f.Join(1, Fixture::MakeHello("Alice", 0xA11CE)));
		f.fake->Deliver(1, Built(junk));  // her game walks its cells again in the new run
		REQUIRE(f.Join(2, Fixture::MakeHello("Bob")));
		const auto batches = Decoded(Received(f, 2), MT::kWorkshopItems, Protocol::DecodeWorkshopItems);
		REQUIRE(batches.size() == 1);
		REQUIRE(batches[0].size() == 1);
		CHECK(batches[0][0].refId == 0x0001A2B3);
		CHECK(batches[0][0].op == Protocol::WorkshopOp::kScrapped);
	}
}

// --- What a client is believed about (docs/AUDIT-LIFETIME.md, network trust) ---------------------

namespace
{
	std::vector<std::uint8_t> Throw()
	{
		return Protocol::Encode(Protocol::Shot{ 0, 0, Protocol::ShotAction::kThrow }, MT::kReportShot);
	}

	std::vector<std::uint8_t> Explosion(float a_x, float a_y)
	{
		return Protocol::Encode(Protocol::Explosion{ 0, 0x0001D2EE, a_x, a_y, 0.0f, 0, 0x0000003C }, MT::kReportExplosion);
	}

	std::vector<std::uint8_t> SomeFace(float a_weight)
	{
		Protocol::Face face;
		face.female = true;
		face.race = 0x00013746;
		face.headParts = { 0x0004DA7A };
		face.hairColor = 0x0005D7A1;
		face.weight[0] = a_weight, face.weight[1] = 0.5f, face.weight[2] = 0.3f;
		return Protocol::Encode(face, MT::kReportFace);
	}
}

TEST("server trust: a death reported by someone who doesn't run the actor is dropped")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC, Reason::kInteract));
	Clear(f, { 1, 2 });

	f.fake->Deliver(2, Death(NPC, true));  // Bob doesn't run it
	CHECK(Count(Received(f, 1), MT::kActorDied) == 0);

	f.fake->Deliver(1, Death(NPC, true));  // Alice does
	const auto deaths = Decoded(Received(f, 2), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].playerId == alice);
}

TEST("server trust: two players fighting one raider: the one whose takeover was refused still gets the kill")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));  // Alice's game runs the raider
	Together(f, { 1, 2 });
	Clear(f, { 1, 2 });

	// Bob shoots it: his game reports its health and asks to take it over, which is refused (it changed hands
	// moments ago), so it stays Alice's. Then he kills it.
	f.fake->Deliver(2, Health(NPC, 0.3f));
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, alice));
	f.fake->Deliver(2, DeathAt(NPC, true, 250.0f));

	const auto toAlice = Received(f, 1);
	const auto deaths = Decoded(toAlice, MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == NPC);
	CHECK(deaths[0].playerId == bob);  // Alice's kill feed names Bob, and her copy is pushed by his stand-in
	CHECK(deaths[0].killed);
	CHECK(deaths[0].x == 250.0f);      // and lies where it fell for him
	CHECK(HasOwner(Owners(toAlice), NPC, 0));  // her game stops running a corpse
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, 0));

	// Her own copy falls as the news arrives and her game reports it too: nobody hears of it twice.
	f.fake->Deliver(1, Death(NPC));
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);
	// Nobody can run it again, and a newcomer finds it dead where Bob dropped it.
	f.fake->Deliver(1, Claim(NPC));
	CHECK(Owners(Received(f, 1)).empty());
	JoinAs(f, 3, "Carol");
	const auto toCarol = Received(f, 3);
	const auto world = WorldStates(toCarol);
	REQUIRE(world.size() == 1);
	CHECK(std::ranges::contains(world[0].deadActors, NPC));
	const auto placed = Decoded(toCarol, MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(placed.size() == 1);
	CHECK(placed[0].x == 250.0f);
}

TEST("server trust: a one-shot kill counts: the takeover claim from the hit, then the death, back to back")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim({ { NPC, Reason::kUnowned }, { NPC2, Reason::kUnowned } }));
	Clear(f, { 1, 2 });

	// A sneak headshot: no health report (it died of the hit), just the claim the hit made and the death a
	// frame later, as Session::Frame sends them.
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	f.fake->Deliver(2, Death(NPC, true));
	const auto deaths = Decoded(Received(f, 1), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].playerId == bob);

	// The other order is no kill of Bob's: a death first, then a claim, says nothing about a fight.
	f.fake->Deliver(2, Death(NPC2, true));
	f.fake->Deliver(2, Claim(NPC2, Reason::kInteract));
	CHECK(Count(Received(f, 1), MT::kActorDied) == 0);
	JoinAs(f, 3, "Carol");
	const auto world = WorldStates(Received(f, 3));
	REQUIRE(world.size() == 1);
	CHECK(!std::ranges::contains(world[0].deadActors, NPC2));
}

TEST("server trust: in a three-player fight, only those who fought the raider can kill it, and a dropped kill is logged")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	const auto carol = JoinAs(f, 3, "Carol");
	f.fake->Deliver(1, Claim(NPC));
	f.fake->Deliver(2, Health(NPC, 0.6f));  // Bob is fighting it; Carol is not
	Clear(f, { 1, 2, 3 });

	f.fake->Deliver(3, Death(NPC, true));
	CHECK(Count(Received(f, 1), MT::kActorDied) == 0);
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);
	CHECK(f.Logged(std::format("death of {:08X} from player {} dropped: player {} runs it", NPC, carol, alice)));
	// Nor does a fight make Carol's say-so a found-dead report: only the host's game is believed about those.
	f.fake->Deliver(3, Health(NPC, 0.5f));
	f.fake->Deliver(3, FoundDeadReport(NPC));
	CHECK(Count(Received(f, 1), MT::kActorDied) == 0);

	// Carol's fight now counts: her kill is everyone's.
	f.fake->Deliver(3, Death(NPC, true));
	const auto deaths = Decoded(Received(f, 1), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].playerId == carol);
	CHECK(Count(Received(f, 2), MT::kActorDied) == 1);
}

TEST("server trust: a fight long over is no licence to kill the NPC")
{
	Server::Options options;
	options.deathGrace = 600s;  // the test moves the server clock past it (Advance)
	Fixture    f{ options };
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));
	f.fake->Deliver(2, Health(NPC, 0.9f));
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	Clear(f, { 1, 2 });

	f.Advance(601s);  // past deathGrace
	f.fake->Deliver(2, Death(NPC, true));
	CHECK(Count(Received(f, 1), MT::kActorDied) == 0);
	CHECK(f.Logged("dropped"));
	// Alice's game still runs it, and her report of its death is believed as always.
	f.fake->Deliver(1, Death(NPC, true));
	const auto deaths = Decoded(Received(f, 2), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].playerId == alice);
}

TEST("server trust: a death its runner's game says a friend's blow dealt is that friend's kill for everyone, if they were fighting it")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	const auto carol = JoinAs(f, 3, "Carol");
	f.fake->Deliver(1, Claim(std::vector<Protocol::ActorClaim>{ { NPC, Reason::kUnowned }, { NPC2, Reason::kUnowned }, { NPC3, Reason::kUnowned } }));
	// Bob's hit on his copy of the first goes to Alice's game as damage, where it takes the last of its health.
	f.fake->Deliver(2, Damage(NPC, 0.4f));
	Together(f, { 1, 2, 3 });
	Clear(f, { 1, 2, 3 });

	// Alice's game reports the death as the fall begins: not its own player's kill, and it names Bob.
	f.fake->Deliver(1, FriendsKillAt(NPC, bob, 250.0f));
	for (const PeerId peer : { PeerId{ 2 }, PeerId{ 3 } }) {
		const auto deaths = Decoded(Received(f, peer), MT::kActorDied, Protocol::DecodeActorDeath);
		REQUIRE(deaths.size() == 1);
		CHECK(deaths[0].refId == NPC);
		CHECK(deaths[0].playerId == alice);  // the reporter, as ever: where the corpse comes to rest is its word
		CHECK(!deaths[0].killed);
		CHECK(deaths[0].killerId == bob);
		CHECK(Protocol::KillerOf(deaths[0]) == bob);
		CHECK(deaths[0].x == 250.0f);
	}
	CHECK(Count(Received(f, 1), MT::kActorDied) == 0);  // Alice's game shows the kill itself

	// Where the corpse came to rest, from Alice's game at the end of the fall: the same death once more, nobody's kill,
	// whatever it names.
	f.fake->Deliver(1, FriendsKillAt(NPC, bob, 900.0f));
	const auto rest = Decoded(Received(f, 3), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(rest.size() == 1);
	CHECK(rest[0].x == 900.0f);
	CHECK(Protocol::KillerOf(rest[0]) == 0);
	Together(f, { 1, 2, 3 });
	Clear(f, { 1, 2, 3 });

	// Carol never touched the second: Alice's game can't hand her the kill. The death is still its runner's word.
	f.fake->Deliver(1, FriendsKillAt(NPC2, carol, 300.0f));
	auto deaths = Decoded(Received(f, 2), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == NPC2);
	CHECK(deaths[0].playerId == alice);
	CHECK(Protocol::KillerOf(deaths[0]) == 0);

	// Nor is its own player named this way (that is `killed`), nor a player who isn't here; and a report that says both
	// "my kill" and "theirs" is no death at all.
	f.fake->Deliver(1, Protocol::Encode(Protocol::ActorDeath{ .refId = NPC3, .killed = true, .killerId = bob }, MT::kReportDeath));
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);
	f.fake->Deliver(1, FriendsKillAt(NPC3, alice, 300.0f));
	deaths = Decoded(Received(f, 2), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == NPC3);
	CHECK(Protocol::KillerOf(deaths[0]) == 0);
}

TEST("server trust: a friend whose blows on an NPC are long past is not named as its killer, and one who fought it but doesn't run it can name the other fighter")
{
	Server::Options options;
	options.deathGrace = 600s;  // the test moves the server clock past it (Advance)
	Fixture    f{ options };
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	const auto carol = JoinAs(f, 3, "Carol");
	f.fake->Deliver(1, Claim(std::vector<Protocol::ActorClaim>{ { NPC, Reason::kUnowned }, { NPC2, Reason::kUnowned } }));
	f.fake->Deliver(2, Damage(NPC, 0.4f));
	f.fake->Deliver(2, Damage(NPC2, 0.4f));
	Together(f, { 1, 2, 3 });
	Clear(f, { 1, 2, 3 });

	f.Advance(601s);  // past deathGrace
	f.fake->Deliver(1, FriendsKillAt(NPC, bob, 250.0f));
	auto deaths = Decoded(Received(f, 3), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].playerId == alice);
	CHECK(Protocol::KillerOf(deaths[0]) == 0);

	// The second changes hands between the blow and the death (Carol's game takes it over): Alice's game, where it ran
	// until now and died of Bob's blow, is still believed about the death, and about Bob, who hit it again just now.
	f.fake->Deliver(2, Damage(NPC2, 0.2f));
	f.fake->Deliver(3, Claim(NPC2, Reason::kInteract));
	REQUIRE(HasOwner(Owners(Received(f, 3)), NPC2, carol));
	Together(f, { 1, 2, 3 });
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(1, FriendsKillAt(NPC2, bob, 250.0f));
	deaths = Decoded(Received(f, 3), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == NPC2);
	CHECK(deaths[0].playerId == alice);
	CHECK(Protocol::KillerOf(deaths[0]) == bob);
}

TEST("server trust: a death of an actor nobody runs is taken from anyone")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	f.fake->Deliver(2, Death(NPC2));
	CHECK(Count(Received(f, 1), MT::kActorDied) == 1);
}

namespace
{
	constexpr std::uint64_t HOST_IDENTITY = 0x1111;

	Server::Options HostedOptions()
	{
		Server::Options options;
		options.hostIdentity = HOST_IDENTITY;
		return options;
	}

	// The host's own game: on the server's machine, with the identity the server was started for.
	std::uint32_t JoinAsHost(Fixture& a_f, PeerId a_peer)
	{
		a_f.fake->SetLocal(a_peer);
		return JoinAs(a_f, a_peer, "Host", HOST_IDENTITY);
	}
}

// The host's save is the truth about its own kills: the world state sent to the host's game leaves out the deaths that game
// reported (Server's hostDeaths), as no player gets their own pickups. A save of the host's from before the kill has the NPC
// alive, and its offer to run it brings it back for everyone; a friend's kill still goes to the host's game.
namespace
{
	// Whether the world state in a_packets lists a_ref dead.
	bool ListsDead(const Packets& a_packets, std::uint32_t a_ref)
	{
		return std::ranges::any_of(WorldStates(a_packets), [&](const Protocol::WorldState& a_state) { return std::ranges::contains(a_state.deadActors, a_ref); });
	}

	// Whether a_packets tell a_ref's death one by one (with where it fell, ahead of the world state, or relayed).
	bool ToldDeath(const Packets& a_packets, std::uint32_t a_ref)
	{
		return std::ranges::any_of(Decoded(a_packets, MT::kActorDied, Protocol::DecodeActorDeath), [&](const Protocol::ActorDeath& a_death) { return a_death.refId == a_ref; });
	}

	std::vector<std::uint8_t> LoadRequest()
	{
		return Protocol::Encode(Protocol::WorldRequest{ 0, 0, Protocol::WorldRequest::kLoad });
	}

	// Far enough from the host (outdoors, at the origin) that a friend's game doesn't have what dies there loaded.
	constexpr float FAR_AWAY = 100000.0f;
}

TEST("server world: the host's game isn't sent its own deaths after a load or a rejoin; friends' games are, and a friend's death goes to the host's game")
{
	Fixture f{ HostedOptions() };
	JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob", 0xB0B);
	f.fake->SetLocal(4);
	JoinAs(f, 4, "Bot", 0x2222);  // on the server's machine, but not the host's game
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, FAR_AWAY, 0.0f));  // nobody else near: what the host's game kills is its world's own
	f.fake->Deliver(4, StateAt(1, -FAR_AWAY, 0.0f));
	Clear(f, { 1, 2, 4 });

	f.fake->Deliver(1, DeathAt(NPC, true, 100.0f));  // the host kills one, its corpse at a known place
	f.fake->Deliver(1, FoundDeadReport(NPC3));       // and finds one dead in its world
	f.fake->Deliver(2, DeathAt(NPC2, true, FAR_AWAY + 50.0f));  // Bob kills another, where he is
	f.fake->Deliver(1, FoundDeadReport(NPC2));       // the host's game finding Bob's kill dead later doesn't make it the host's
	f.fake->Deliver(2, Death(NPC));                  // nor Bob's report of the host's kill make it Bob's
	Clear(f, { 1, 2, 4 });

	// The host loads a save: Bob's kill, not its own, neither in the list nor ahead of it with a place.
	f.fake->Deliver(1, LoadRequest());
	auto toHost = Received(f, 1);
	REQUIRE(!WorldStates(toHost).empty());
	CHECK(ListsDead(toHost, NPC2));
	CHECK(ToldDeath(toHost, NPC2));
	CHECK(!ListsDead(toHost, NPC));
	CHECK(!ToldDeath(toHost, NPC));
	CHECK(!ListsDead(toHost, NPC3));

	// Bob loads a save: all three.
	f.fake->Deliver(2, LoadRequest());
	const auto toBob = Received(f, 2);
	CHECK(ListsDead(toBob, NPC));
	CHECK(ToldDeath(toBob, NPC));
	CHECK(ListsDead(toBob, NPC2));
	CHECK(ListsDead(toBob, NPC3));
	// So does another game on the host's machine, and a newcomer.
	f.fake->Deliver(4, LoadRequest());
	const auto toBot = Received(f, 4);
	CHECK(ListsDead(toBot, NPC));
	CHECK(ListsDead(toBot, NPC3));
	JoinAs(f, 3, "Carol", 0xCA7);
	const auto toCarol = Received(f, 3);
	CHECK(ListsDead(toCarol, NPC));
	CHECK(ListsDead(toCarol, NPC2));
	CHECK(ListsDead(toCarol, NPC3));

	// The host's game drops out and comes back on a new connection: the same.
	f.fake->Drop(1);
	f.fake->SetLocal(5);
	REQUIRE(f.Join(5, Fixture::MakeHello("Host", HOST_IDENTITY)));
	toHost = Received(f, 5);
	REQUIRE(!WorldStates(toHost).empty());
	CHECK(ListsDead(toHost, NPC2));
	CHECK(!ListsDead(toHost, NPC));
	CHECK(!ListsDead(toHost, NPC3));
}

TEST("server world: the host's game offering its own kill alive again, from a save before it, brings it back for everyone; a friend's kill stays")
{
	auto options = HostedOptions();
	options.aliveAgainGrace = 300s;  // long, so a busy PC can't end it early; Fixture::Advance crosses it
	Fixture    f{ options };
	const auto host = JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob", 0xB0B);
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, FAR_AWAY, 0.0f));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, DeathAt(NPC, true, 100.0f));
	f.fake->Deliver(2, DeathAt(NPC2, true, FAR_AWAY + 50.0f));
	CHECK(ToldDeath(Received(f, 2), NPC));
	CHECK(ToldDeath(Received(f, 1), NPC2));
	f.Advance(300s + 50ms);

	// The host quickloads a save from before its kill. Its game, told nothing of it, offers the raider it has alive: not
	// believed while its world may still be catching up...
	f.fake->Deliver(1, LoadRequest());
	const auto toHost = Received(f, 1);
	CHECK(!ListsDead(toHost, NPC));
	CHECK(ListsDead(toHost, NPC2));
	f.fake->Deliver(1, Claim(NPC));
	CHECK(Owners(Received(f, 1)).empty());
	CHECK(!f.Logged("alive again"));

	// ...then, a grace after its request, it is the host's world's own: alive again for everyone, run by the host's game.
	f.Advance(300s + 50ms);
	f.fake->Deliver(1, Claim(NPC));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, host));
	CHECK(HasOwner(Owners(Received(f, 1)), NPC, host));
	CHECK(f.Logged(std::format("{:08X} is alive again in the host's world", NPC)));
	f.fake->Deliver(2, LoadRequest());
	const auto toBob = Received(f, 2);
	CHECK(!ListsDead(toBob, NPC));
	CHECK(!ToldDeath(toBob, NPC));
	CHECK(ListsDead(toBob, NPC2));
	JoinAs(f, 3, "Carol", 0xCA7);
	CHECK(!ListsDead(Received(f, 3), NPC));

	// It can die again, and this time Bob kills it: his kill goes to the host's game, after a load too.
	f.fake->Deliver(2, Claim(NPC, Reason::kInteract));
	f.fake->Deliver(2, Death(NPC));
	CHECK(ToldDeath(Received(f, 1), NPC));
	f.fake->Deliver(1, LoadRequest());
	CHECK(ListsDead(Received(f, 1), NPC));
}

TEST("server world: the host's own deaths stay its own after the server restarts, whatever player id its game has then; an older file's go to it")
{
	const TempSessionFile file;
	auto                  options = HostedOptions();
	options.sessionFile = file.path.string();
	{
		Fixture f{ options };
		JoinAsHost(f, 1);
		JoinAs(f, 2, "Bob", 0xB0B);
		f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
		f.fake->Deliver(2, StateAt(1, FAR_AWAY, 0.0f));
		Clear(f, { 1, 2 });
		f.fake->Deliver(1, DeathAt(NPC, true, 100.0f));
		f.fake->Deliver(2, Death(NPC2));
		Clear(f, { 1, 2 });
	}  // stopping saves
	auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	CHECK(saved->hostDeaths == std::vector<std::uint32_t>{ NPC });
	CHECK(saved->deadActors.size() == 2);
	{
		Fixture f{ options };
		JoinAsHost(f, 1);
		const auto toHost = Received(f, 1);
		CHECK(!ListsDead(toHost, NPC));
		CHECK(ListsDead(toHost, NPC2));
		CHECK(f.Logged("2 dead (1 by the host's game)"));
		JoinAs(f, 2, "Bob", 0xB0B);
		CHECK(ListsDead(Received(f, 2), NPC));
	}

	// The host's game under another player id (its identity unknown to the file): still the host's game.
	saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	saved->identities.clear();
	saved->nextId = 7;
	REQUIRE(SessionFile::Save(file.path, *saved));
	{
		Fixture    f{ options };
		const auto host = JoinAsHost(f, 1);
		CHECK(host == 7);
		const auto toHost = Received(f, 1);
		CHECK(!ListsDead(toHost, NPC));
		CHECK(ListsDead(toHost, NPC2));
	}

	// A file before layout 44 knows no reporter: its deaths go to the host's game as they did, and the host's kills since
	// are its own.
	saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	saved->hostDeaths.clear();
	REQUIRE(SessionFile::Save(file.path, *saved));
	{
		Fixture f{ options };
		JoinAsHost(f, 1);
		const auto toHost = Received(f, 1);
		CHECK(ListsDead(toHost, NPC));
		CHECK(ListsDead(toHost, NPC2));
		f.fake->Deliver(1, Death(NPC3));
		f.fake->Deliver(1, LoadRequest());
		const auto again = Received(f, 1);
		CHECK(ListsDead(again, NPC));
		CHECK(!ListsDead(again, NPC3));
	}
	saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	CHECK(saved->hostDeaths == std::vector<std::uint32_t>{ NPC3 });
}

TEST("server world: a host's kill a friend may have seen is a shared event, replayed to the host's game after a load as before")
{
	constexpr std::uint32_t VAULT = 0x0001A001;  // an interior cell
	constexpr std::uint32_t OTHER_VAULT = 0x0001A002;
	constexpr std::uint32_t NPC4 = 0x0001F004;
	constexpr std::uint32_t NPC5 = 0x0001F005;
	auto                    options = HostedOptions();
	options.aliveAgainGrace = 300s;
	Fixture f{ options };
	JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob", 0xB0B);
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, 2000.0f, 0.0f));  // beside the host outdoors: the raiders are loaded in his game too
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, DeathAt(NPC, true, 100.0f));
	f.fake->Deliver(1, FoundDeadReport(NPC2));  // found dead with no place: where the host stands counts
	Clear(f, { 1, 2 });

	// The host bleeds out mid-fight and its game loads the newest save, from before the fight: both deaths are told again,
	// so its game kills its copies and both games agree.
	f.Advance(300s + 50ms);
	f.fake->Deliver(1, LoadRequest());
	auto toHost = Received(f, 1);
	CHECK(ListsDead(toHost, NPC));
	CHECK(ToldDeath(toHost, NPC));
	CHECK(ListsDead(toHost, NPC2));

	// Indoors, anywhere in the same cell is near; another cell is not, however close its numbers.
	f.fake->Deliver(1, StateAt(2, 0.0f, 0.0f, 0.0f, VAULT));
	f.fake->Deliver(2, StateAt(2, 50000.0f, 0.0f, 0.0f, VAULT));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, DeathAt(NPC3, true, 10.0f));
	f.fake->Deliver(2, StateAt(3, 10.0f, 0.0f, 0.0f, OTHER_VAULT));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, DeathAt(NPC4, true, 10.0f));
	// Outdoors, a friend far from where it fell but near the host is not near the death.
	f.fake->Deliver(1, StateAt(3, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(4, -4000.0f, 0.0f));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, DeathAt(NPC5, true, 9000.0f));
	f.fake->Deliver(1, LoadRequest());
	toHost = Received(f, 1);
	CHECK(ListsDead(toHost, NPC3));
	CHECK(!ListsDead(toHost, NPC4));
	CHECK(!ListsDead(toHost, NPC5));
}

TEST("server world: a friend whose game hasn't said where it is counts as near; with no friend here the host's kill is its own")
{
	Fixture f{ HostedOptions() };
	JoinAsHost(f, 1);
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	JoinAs(f, 2, "Bob", 0xB0B);  // no state yet
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, DeathAt(NPC, true, 100.0f));
	Clear(f, { 1, 2 });
	f.fake->Drop(2);
	Clear(f, { 1 });
	f.fake->Deliver(1, DeathAt(NPC2, true, 100.0f));  // alone now
	f.fake->Deliver(1, LoadRequest());
	const auto toHost = Received(f, 1);
	CHECK(ListsDead(toHost, NPC));
	CHECK(!ListsDead(toHost, NPC2));
}

TEST("server world: the host's kill of an NPC a far friend's game runs, believed as it fought it, is its own; with the friend near it is shared")
{
	Fixture f{ HostedOptions() };
	JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob", 0xB0B);
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, FAR_AWAY, 0.0f));
	f.fake->Deliver(2, Claim({ { NPC, Reason::kUnowned }, { NPC2, Reason::kUnowned } }));  // alive in Bob's game, which runs them
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Claim(NPC, Reason::kInteract));  // the host hits it: a takeover, refused, and the fight noted
	f.fake->Deliver(1, DeathAt(NPC, true, 100.0f));
	CHECK(ToldDeath(Received(f, 2), NPC));  // believed
	f.fake->Deliver(2, StateAt(2, 500.0f, 0.0f));  // Bob comes over
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Claim(NPC2, Reason::kInteract));
	f.fake->Deliver(1, DeathAt(NPC2, true, 100.0f));
	CHECK(ToldDeath(Received(f, 2), NPC2));

	f.fake->Deliver(1, LoadRequest());
	const auto toHost = Received(f, 1);
	CHECK(!ListsDead(toHost, NPC));
	CHECK(ListsDead(toHost, NPC2));
}

TEST("server world: an essential NPC the host's world killed comes back when the host's game, from a save before it, offers it")
{
	auto options = HostedOptions();
	options.aliveAgainGrace = 300s;
	Fixture    f{ options };
	const auto host = JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob", 0xB0B);
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, FAR_AWAY, 0.0f));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, DeathAt(NPC, true, 100.0f));  // a quest's script kills it in the host's game
	f.fake->Deliver(2, DeathAt(NPC2, true, FAR_AWAY));
	Clear(f, { 1, 2 });
	f.Advance(300s + 50ms);
	f.fake->Deliver(1, LoadRequest());
	Clear(f, { 1 });
	f.Advance(300s + 50ms);

	// Its game, never told, has it alive and essential: its offer is the revival, as for any other.
	f.fake->Deliver(1, Claim(std::vector<Protocol::ActorClaim>{ { NPC, Reason::kUnowned, true } }));
	CHECK(HasOwner(Owners(Received(f, 2)), NPC, host));
	CHECK(f.Logged(std::format("{:08X} is alive again in the host's world", NPC)));
	// Bob's kill of one it keeps essential is no such thing: it stays dead (the host's game holds that death).
	f.fake->Deliver(1, Claim(std::vector<Protocol::ActorClaim>{ { NPC2, Reason::kUnowned, true } }));
	CHECK(!HasOwner(Owners(Received(f, 2)), NPC2, host));
	JoinAs(f, 3, "Carol", 0xCA7);
	const auto toCarol = Received(f, 3);
	CHECK(!ListsDead(toCarol, NPC));
	CHECK(ListsDead(toCarol, NPC2));
}

TEST("server world: a saved host's death no longer dead is dropped at load, and a new session for another load order has none")
{
	const TempSessionFile file;
	auto                  options = HostedOptions();
	options.sessionFile = file.path.string();
	SessionFile::Snapshot snapshot;
	snapshot.contentHash = 0x1234;  // Fixture::MakeHello's
	snapshot.sessionId = 0x5E55;
	snapshot.nextId = 2;
	snapshot.identities = { { HOST_IDENTITY, 1 } };
	snapshot.deadActors = { NPC, NPC2 };
	snapshot.hostDeaths = { NPC, NPC3 };  // NPC3 isn't dead in the file
	REQUIRE(SessionFile::Save(file.path, snapshot));
	{
		Fixture f{ options };
		JoinAsHost(f, 1);
		const auto toHost = Received(f, 1);
		CHECK(f.Logged("2 dead (1 by the host's game)"));
		CHECK(!ListsDead(toHost, NPC));
		CHECK(ListsDead(toHost, NPC2));
	}
	auto saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	CHECK(saved->hostDeaths == std::vector<std::uint32_t>{ NPC });
	CHECK((saved->deadActors == std::vector<std::uint32_t>{ NPC, NPC2 }));  // sorted: the same session, the same file

	// Another load order: a new session, with nothing of the old one's deaths.
	{
		Fixture f{ options };
		auto    hello = Fixture::MakeHello("Host", HOST_IDENTITY);
		hello.contentHash = 0x9999;
		f.fake->SetLocal(1);
		REQUIRE(f.Join(1, hello));
		CHECK(f.Logged("starting a new session"));
		f.fake->Deliver(1, LoadRequest());
		CHECK(!ListsDead(Received(f, 1), NPC2));
	}
	saved = SessionFile::Load(file.path);
	REQUIRE(saved);
	CHECK(saved->deadActors.empty());
	CHECK(saved->hostDeaths.empty());
}

TEST("server world: on a dedicated server no game is the host's: every death goes to every game, the player here longest's too")
{
	Fixture f;  // no host's identity
	JoinAs(f, 1, "Alice", 0xA11CE);
	JoinAs(f, 2, "Bob", 0xB0B);
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Death(NPC));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, LoadRequest());
	CHECK(ListsDead(Received(f, 1), NPC));
}

TEST("server trust: the host's game is believed about an NPC dead in its save that another player runs")
{
	Fixture    f{ HostedOptions() };
	const auto host = JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	f.fake->SetLocal(4);
	JoinAs(f, 4, "Bot", 0x2222);  // on the server's machine, but not the host's game
	f.fake->Deliver(2, Claim({ { NPC, Reason::kUnowned }, { NPC2, Reason::kUnowned } }));  // alive in Bob's game
	Clear(f, { 1, 2, 3, 4 });

	f.fake->Deliver(3, FoundDeadReport(NPC2));  // Carol isn't the host
	f.fake->Deliver(4, FoundDeadReport(NPC2));  // nor is the bot
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);

	f.fake->Deliver(1, FoundDeadReport(NPC));  // found dead in the host's save
	const auto packets = Received(f, 2);
	const auto deaths = Decoded(packets, MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == NPC);
	CHECK(deaths[0].playerId == host);
	CHECK(deaths[0].foundDead);
	CHECK(!deaths[0].killed);
	CHECK(deaths[0].x == 0.0f && deaths[0].y == 0.0f && deaths[0].z == 0.0f);  // Bob's copy dies where it stands
	CHECK(HasOwner(Owners(packets), NPC, 0));  // Bob's game gives it up
	CHECK(Count(Received(f, 3), MT::kActorDied) == 1);

	f.fake->Deliver(2, Claim(NPC));
	CHECK(Owners(Received(f, 2)).empty());
}

TEST("server trust: the host's game isn't believed about an NPC another player runs dying in front of it")
{
	Fixture f{ HostedOptions() };
	JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(2, Claim({ { NPC, Reason::kUnowned }, { NPC2, Reason::kUnowned } }));
	Together(f, { 1, 2 });
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, DeathAt(NPC, false, 100.0f));  // the host's copy fell over: Bob's game runs it, alive
	f.fake->Deliver(1, DeathAt(NPC2, true, 100.0f));  // or the host shot it before its game took it over
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);

	// The same death found again after a reconnect or a load: still Bob's game's to judge.
	f.fake->Deliver(1, FoundDeadReport(NPC));
	f.fake->Deliver(1, FoundDeadReport(NPC2));
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);

	f.fake->Deliver(2, DeathAt(NPC, true, 100.0f));  // Bob's game, which runs it, is believed
	CHECK(Count(Received(f, 1), MT::kActorDied) == 1);
}

TEST("server trust: a death the host's game saw happen without a corpse position isn't a found-dead report")
{
	Fixture f{ HostedOptions() };  // everyone on their own story
	JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(2, Claim({ { NPC, Reason::kUnowned }, { NPC2, Reason::kUnowned } }));  // alive in Bob's game
	Clear(f, { 1, 2 });

	// A quest's script in the host's game kills a character with no 3D there: nobody killed it and no place
	// is known, the same as a found-dead report but for the flag. The host's story doesn't decide Bob's.
	f.fake->Deliver(1, Death(NPC, false));
	f.fake->Deliver(1, Death(NPC2, true));  // or the host's own kill of one it can't see
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);
	CHECK(Owners(Received(f, 2)).empty());  // Bob's game keeps running them

	// Found dead after a load, it is still the same death the host's game saw happen.
	f.fake->Deliver(1, FoundDeadReport(NPC));
	f.fake->Deliver(1, FoundDeadReport(NPC2));
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);

	f.fake->Deliver(2, Death(NPC, false));  // Bob's game, which runs it, is believed
	CHECK(Count(Received(f, 1), MT::kActorDied) == 1);
}

TEST("server trust: nor about one it has had alive this session")
{
	Fixture    f{ HostedOptions() };
	JoinAsHost(f, 1);
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));  // the host's game ran it: alive there
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Release(NPC));
	f.fake->Deliver(2, Claim({ { NPC, Reason::kUnowned }, { NPC2, Reason::kUnowned }, { NPC3, Reason::kUnowned } }));
	f.fake->Deliver(1, Health(NPC2, 0.5f));  // the host hit it: alive there
	f.fake->Deliver(1, Claim(NPC3, Reason::kInteract));  // the host hit its corpse: that says nothing (and Bob's game keeps it)
	const auto owners = Owners(Received(f, 1));
	REQUIRE(HasOwner(owners, NPC, bob));
	REQUIRE(HasOwner(owners, NPC3, bob));
	Clear(f, { 2 });

	f.fake->Deliver(1, FoundDeadReport(NPC));
	f.fake->Deliver(1, FoundDeadReport(NPC2));
	f.fake->Deliver(1, FoundDeadReport(NPC3));
	const auto deaths = Decoded(Received(f, 2), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == NPC3);
}

TEST("server trust: an NPC the session knows is dead hurts nobody")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Death(NPC, false));
	Together(f, { 1, 2 });
	Clear(f, { 1, 2 });

	f.fake->Deliver(2, Hit(alice, 10.0f, false, NPC));  // still alive in Bob's game for a moment
	CHECK(Count(Received(f, 1), MT::kPlayerDamaged) == 0);
	f.fake->Deliver(2, Claim(NPC2));  // one Bob's game runs
	Clear(f, { 1, 2 });
	f.fake->Deliver(2, Hit(alice, 10.0f, false, NPC2));
	CHECK(Count(Received(f, 1), MT::kPlayerDamaged) == 1);
}

// specs/tla/NpcAttack.tla: an NPC hurts each player from one game's copy of it. Passed on from another game's copy, the
// victim took its blows twice: once from their own copy and once more from the reporter's.
TEST("server trust: an NPC's hit on a stand-in is passed on only from the game that runs it")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	Together(f, { 1, 2 });
	Clear(f, { 1, 2 });

	// Nobody runs it (it has just loaded in both games): Bob's own copy fights him in his game.
	f.fake->Deliver(1, Hit(bob, 10.0f, false, NPC));
	CHECK(Count(Received(f, 2), MT::kPlayerDamaged) == 0);
	CHECK(f.Logged(std::format("a hit by {:08X} on a stand-in from player {} not passed on: nobody runs it", NPC, alice)));

	// Bob's game runs it (a claim crossed Alice's report): his own NPC hurts him.
	f.fake->Deliver(2, Claim(NPC));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Hit(bob, 10.0f, false, NPC));
	CHECK(Count(Received(f, 2), MT::kPlayerDamaged) == 0);

	// Its hits on Alice's stand-in in Bob's game reach her; a spawn's are judged by its owner as before.
	f.fake->Deliver(2, Hit(alice, 10.0f, false, NPC));
	CHECK(Count(Received(f, 1), MT::kPlayerDamaged) == 1);
	// A hit naming no NPC (a plugin the reporter's game lacks) is judged by the victim's game.
	f.fake->Deliver(1, Hit(bob, 10.0f, false, 0));
	CHECK(Count(Received(f, 2), MT::kPlayerDamaged) == 1);
}

TEST("server trust: a hit is capped per hit and per second")
{
	Fixture    f;
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(NPC));  // Alice's game runs it
	Together(f, { 1, 2 });
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Hit(bob, 5000.0f, false, NPC));
	auto damage = Decoded(Received(f, 2), MT::kPlayerDamaged, Protocol::DecodePlayerHit);
	REQUIRE(damage.size() == 1);
	CHECK(damage[0].damage == 500.0f);

	for (int i = 0; i < 10; ++i) {
		f.fake->Deliver(1, Hit(bob, 500.0f, false, NPC));
	}
	damage = Decoded(Received(f, 2), MT::kPlayerDamaged, Protocol::DecodePlayerHit);
	float total = 0.0f;
	for (const auto& d : damage) {
		total += d.damage;
	}
	CHECK(total <= 1000.0f);  // 1500 a second, 500 already spent
	CHECK(f.Logged("a hit from player 1 dropped: more damage a second than a fight deals"));
}

TEST("server trust: a second face within five seconds isn't passed on straight away")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, SomeFace(0.2f));
	f.fake->Deliver(1, SomeFace(0.9f));
	CHECK(Count(Received(f, 2), MT::kPlayerFace) == 1);
}

TEST("server trust: an explosion is relayed near its reporter, reliably, with no throw or shot before it")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Protocol::PlayerState state;
	state.sequence = 1;
	state.worldspace = 0x0000003C;
	state.x = 100.0f, state.y = 100.0f;
	f.fake->Deliver(1, Protocol::Encode(state));
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Explosion(100000.0f, 100000.0f));  // far from Alice
	CHECK(Count(Received(f, 2), MT::kExplosion) == 0);
	// Near her, with no throw or shot: a car her companion set burning, a mine her grenade set off long after. The game
	// that runs an NPC it reaches deals its blow there; a report dropped was a blow dealt nowhere.
	f.fake->Deliver(1, Explosion(600.0f, 300.0f));
	Sync(f, 1);  // handled in order: by the answer to this, the explosion was handled too
	auto sent = f.fake->TakeSent(2);
	std::erase_if(sent, [](const auto& a_sent) { return Protocol::PeekType(a_sent.data) != MT::kExplosion; });
	REQUIRE(sent.size() == 1);
	CHECK(sent[0].reliable);
}

namespace
{
	std::vector<std::uint8_t> ExplosionAt(float a_x, float a_y, float a_z, std::uint32_t a_base = 0x0001D2EE)
	{
		return Protocol::Encode(Protocol::Explosion{ 0, a_base, a_x, a_y, a_z, 0, 0x0000003C }, MT::kReportExplosion);
	}
}

TEST("server world: on a hosted server a joiner's game isn't told an NPC is dead until the host's game has had the NPC in reach for the grace")
{
	Server::Options options = HostedOptions();
	options.aliveAgainGrace = std::chrono::seconds{ 300 };
	options.remindDeadEvery = std::chrono::seconds{ 150 };
	Fixture f{ options };
	JoinAsHost(f, 1);
	JoinAs(f, 2, "Alice");
	JoinAs(f, 3, "Bob");
	f.fake->Deliver(1, StateAt(1, 20000.0f, 0.0f));  // the host is far from the camp
	f.fake->Deliver(2, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(3, StateAt(1, 0.0f, 0.0f));  // Bob, at the camp
	f.fake->Deliver(3, DeathAt(NPC, true, 1.0f));  // Bob's kill: the corpse lies at (1, 0, 0)
	Clear(f, { 1, 2, 3 });

	// Alice walked into the reset camp ahead of the host: her game fights its copy, as it always did.
	f.fake->Deliver(2, Claim(NPC));
	f.Advance(std::chrono::seconds{ 400 });
	f.fake->Deliver(2, Health(NPC, 0.5f));
	f.Advance(std::chrono::seconds{ 400 });
	f.fake->Deliver(2, Claim(NPC));
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);

	// The host arrives: its game has a grace of its own to offer the NPC alive before hers is told it is dead.
	f.fake->Deliver(1, StateAt(2, 100.0f, 0.0f));
	f.Advance(std::chrono::seconds{ 400 });
	f.fake->Deliver(2, Claim(NPC));  // her grace starts here: the host is near now
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);
	f.Advance(std::chrono::seconds{ 200 });
	f.fake->Deliver(2, Claim(NPC));
	f.fake->Settle();
	f.Advance(std::chrono::seconds{ 200 });
	f.fake->Deliver(2, Claim(NPC));
	const auto deaths = Decoded(Received(f, 2), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == NPC);
	CHECK(deaths[0].playerId == 0);
	CHECK(deaths[0].x == 1.0f);
}

TEST("server world: a joiner who reports now and then is not told an NPC is dead just as the host's game arrives, but a grace after")
{
	Server::Options options = HostedOptions();
	options.aliveAgainGrace = std::chrono::seconds{ 300 };
	options.remindDeadEvery = std::chrono::seconds{ 150 };
	Fixture f{ options };
	JoinAsHost(f, 1);
	JoinAs(f, 2, "Alice");
	JoinAs(f, 3, "Bob");
	f.fake->Deliver(1, StateAt(1, 20000.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(3, StateAt(1, 0.0f, 0.0f));  // Bob, at the camp
	f.fake->Deliver(3, DeathAt(NPC, true, 1.0f));
	f.fake->Settle();
	f.Advance(std::chrono::seconds{ 310 });  // past the host's own grace since it asked for the world
	Clear(f, { 1, 2, 3 });

	f.fake->Deliver(2, Claim(NPC));  // the host is away
	f.fake->Settle();
	f.Advance(std::chrono::seconds{ 280 });
	f.fake->Deliver(1, StateAt(2, 100.0f, 0.0f));  // the host arrives
	f.fake->Settle();
	f.Advance(std::chrono::seconds{ 10 });
	f.fake->Deliver(2, Claim(NPC));  // her first report that finds it there
	f.fake->Settle();
	f.Advance(std::chrono::seconds{ 11 });
	f.fake->Deliver(2, Claim(NPC));  // 301 s after her first: the host's game has had 21 s, not a grace
	f.fake->Settle();
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);
	f.Advance(std::chrono::seconds{ 290 });
	f.fake->Deliver(2, Claim(NPC));  // a grace after the host came
	f.fake->Settle();
	REQUIRE(Count(Received(f, 2), MT::kActorDied) == 1);
}

TEST("server trust: an explosion from a player who hasn't said where they are is dropped")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Throw());
	f.fake->Deliver(1, Explosion(100.0f, 100.0f));  // a throw, but nowhere known
	CHECK(Count(Received(f, 2), MT::kExplosion) == 0);

	f.fake->Deliver(1, StateAt(1, 100.0f, 100.0f));
	f.fake->Deliver(1, Explosion(100.0f, 100.0f));
	CHECK(Count(Received(f, 2), MT::kExplosion) == 1);
}

TEST("server trust: an explosion is measured from the thrower in 3D, not just on the map")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, StateAt(1, 100.0f, 100.0f, 0.0f));
	f.fake->Deliver(1, Throw());
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, ExplosionAt(100.0f, 100.0f, 9000.0f));  // straight above her, far up
	CHECK(Count(Received(f, 2), MT::kExplosion) == 0);
	f.fake->Deliver(1, ExplosionAt(100.0f, 100.0f, 300.0f));
	CHECK(Count(Received(f, 2), MT::kExplosion) == 1);
}

TEST("server trust: an explosion far from its reporter is relayed when another player in that space could be hit by it")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Cleo");
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, 20000.0f, 0.0f));
	f.fake->Deliver(3, StateAt(1, -20000.0f, 0.0f, 0.0f, 0x0001F00D));  // indoors
	Clear(f, { 1, 2, 3 });
	// A raider Alice's game runs fires a missile at Bob, 17000 from her: the blast is beside him, and only his game can
	// deal his blow.
	f.fake->Deliver(1, ExplosionAt(17000.0f, 0.0f, 0.0f));
	CHECK(Count(Received(f, 2), MT::kExplosion) == 1);
	CHECK(Count(Received(f, 3), MT::kExplosion) == 1);  // relayed to everyone; each game judges its own reach
	// Far from everyone: dropped. At Cleo's numbers but outdoors, not in her cell: dropped.
	f.fake->Deliver(1, ExplosionAt(40000.0f, 40000.0f, 0.0f));
	f.fake->Deliver(1, ExplosionAt(-19800.0f, 0.0f, 0.0f));
	CHECK(Count(Received(f, 2), MT::kExplosion) == 0);
	CHECK(Count(Received(f, 3), MT::kExplosion) == 0);
	// Beside her, in her cell: relayed.
	f.fake->Deliver(1, Protocol::Encode(Protocol::Explosion{ 0, 0x0001D2EE, -19800.0f, 300.0f, 0.0f, 0x0001F00D, 0 }, MT::kReportExplosion));
	CHECK(Count(Received(f, 3), MT::kExplosion) == 1);
}

TEST("server trust: a joiner's explosions stop at their budget however many throws they report")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, StateAt(1, 100.0f, 100.0f));
	for (int i = 0; i < 20; ++i) {
		f.fake->Deliver(1, Throw());  // throws cost nothing to report
	}
	Clear(f, { 1, 2 });
	for (int i = 0; i < 17; ++i) {
		f.fake->Deliver(1, Explosion(100.0f + static_cast<float>(i), 100.0f));
	}
	CHECK(Count(Received(f, 2), MT::kExplosion) == 16);
	CHECK(f.Logged("reports explosions faster than anyone throws"));
}

TEST("server trust: each joiner's explosions have a budget of their own, whatever the others spend")
{
	// A report a game sends is one its own budget allows (RemoteEdits::ReportGate): what three friends throw at once can't
	// be told from one game, so no share of all joiners' together can drop it.
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	JoinAs(f, 4, "Dave");
	for (PeerId peer = 1; peer <= 3; ++peer) {
		f.fake->Deliver(peer, StateAt(1, 100.0f, 100.0f));
	}
	Clear(f, { 1, 2, 3, 4 });
	for (PeerId peer = 1; peer <= 3; ++peer) {
		for (int i = 0; i < 16; ++i) {
			f.fake->Deliver(peer, Explosion(100.0f + static_cast<float>(i), 100.0f));
		}
	}
	CHECK(Count(Received(f, 4), MT::kExplosion) == 48);
	CHECK(!f.Logged("reports explosions faster than anyone throws"));
}

TEST("server trust: the host's own game has no explosion budget")
{
	Fixture f{ HostedOptions() };
	JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, StateAt(1, 100.0f, 100.0f));
	f.fake->Deliver(1, Throw());
	Clear(f, { 1, 2 });
	for (int i = 0; i < 24; ++i) {
		f.fake->Deliver(1, Explosion(100.0f + static_cast<float>(i), 100.0f));  // a Fat Man into a ghoul pack: a chain of explosions
	}
	CHECK(Count(Received(f, 2), MT::kExplosion) == 24);
}

namespace
{
	// Deaths of NPCs nobody runs, from a_first on (each a different NPC).
	std::vector<std::vector<std::uint8_t>> Deaths(std::uint32_t a_first, int a_count)
	{
		std::vector<std::vector<std::uint8_t>> out;
		for (int i = 0; i < a_count; ++i) {
			out.push_back(Death(a_first + static_cast<std::uint32_t>(i)));
		}
		return out;
	}

	void DeliverAll(Fixture& a_f, PeerId a_peer, const std::vector<std::vector<std::uint8_t>>& a_packets)
	{
		for (const auto& packet : a_packets) {
			a_f.fake->Deliver(a_peer, packet);
		}
	}
}

TEST("server trust: a joiner's deaths stop at their budget and come back with time")
{
	Fixture f;
	f.HoldClock();  // a busy PC can't let more than the 1.1 s through: the clock moves by Advance
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	DeliverAll(f, 1, Deaths(0x00100000, 61));
	CHECK(Count(Received(f, 2), MT::kActorDied) == 60);
	CHECK(f.Logged("reports deaths faster than any fight"));

	f.Advance(1100ms);  // two a second come back
	DeliverAll(f, 1, Deaths(0x00100100, 2));
	CHECK(Count(Received(f, 2), MT::kActorDied) == 2);

	// The one dropped is dropped for good: it isn't in the session's dead either.
	REQUIRE(f.Join(3, Fixture::MakeHello("Carol")));
	const auto world = WorldStates(Received(f, 3));
	REQUIRE(world.size() == 1);
	CHECK(world[0].deadActors.size() == 62);
	CHECK(std::ranges::find(world[0].deadActors, 0x00100000u + 60) == world[0].deadActors.end());
}

TEST("server trust: a flood that goes on says once per 10 seconds that the budget ran out, and how many were dropped")
{
	// The budget refills two a second and a flooder spends them at once: the log used to say so each time.
	Fixture f;
	f.HoldClock();  // the budget refills when the test says
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	DeliverAll(f, 1, Deaths(0x00200000, 62));  // 60 pass, 2 dropped
	REQUIRE(Count(Received(f, 2), MT::kActorDied) == 60);
	f.Advance(1100ms);
	DeliverAll(f, 1, Deaths(0x00200100, 5));  // 2 pass, 3 dropped
	REQUIRE(Count(Received(f, 2), MT::kActorDied) == 2);
	CHECK(f.LoggedTimes("reports deaths faster than any fight") == 1);
	CHECK(f.Logged("(1 dropped since the last such line)"));
}

TEST("server trust: the host's own game reports any number of deaths")
{
	Fixture f{ HostedOptions() };
	JoinAsHost(f, 1);
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	DeliverAll(f, 1, Deaths(0x00100000, 90));  // a big fight, or found dead across a whole settlement
	CHECK(Count(Received(f, 2), MT::kActorDied) == 90);
}

TEST("server trust: a joiner who leaves and comes back as themselves gets no new budget of deaths")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	const auto start = std::chrono::steady_clock::now();
	JoinAs(f, 2, "Mallory", 0x0BAD);
	DeliverAll(f, 2, Deaths(0x00100000, 60));
	CHECK(Count(Received(f, 1), MT::kActorDied) == 60);
	f.fake->Drop(2);
	Sync(f, 1);

	JoinAs(f, 3, "Mallory", 0x0BAD);  // the same game, a new connection
	DeliverAll(f, 3, Deaths(0x00200000, 60));
	const auto again = Count(Received(f, 1), MT::kActorDied);
	const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	CHECK(again <= static_cast<std::size_t>(2.0 * seconds) + 1);  // only what came back with time

	// Saying hello again on the same connection starts her over as a new arrival, with the same budget.
	f.fake->Deliver(3, Protocol::Encode(Fixture::MakeHello("Mallory", 0x0BAD)));
	REQUIRE(f.fake->WaitFor(3, Type(MT::kWelcome)));
	DeliverAll(f, 3, Deaths(0x00300000, 60));
	const auto seconds2 = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	CHECK(again + Count(Received(f, 1), MT::kActorDied) <= static_cast<std::size_t>(2.0 * seconds2) + 1);
}

TEST("server trust: a joiner who comes back as someone new each time gets no more deaths than all joiners' budget")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	const auto  start = std::chrono::steady_clock::now();
	std::size_t relayed = 0;
	for (PeerId mallory = 2; mallory < 6; ++mallory) {
		JoinAs(f, mallory, "Mallory", 0x0BAD0000 + mallory);  // a made-up identity each time
		DeliverAll(f, mallory, Deaths(0x00100000 + 0x1000 * mallory, 60));
		relayed += Count(Received(f, 1), MT::kActorDied);
		f.fake->Drop(mallory);
		Sync(f, 1);
	}
	const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	CHECK(relayed >= 120);  // all joiners' 120 at once
	CHECK(relayed <= 120 + static_cast<std::size_t>(4.0 * seconds) + 1);  // not 60 for every rejoin
}

TEST("server trust: two honest joiners in a big fight each get their own budget of deaths")
{
	Fixture f;
	JoinAs(f, 1, "Host");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Clear(f, { 1, 2, 3 });
	DeliverAll(f, 2, Deaths(0x00100000, 60));
	DeliverAll(f, 3, Deaths(0x00200000, 60));
	CHECK(Count(Received(f, 1), MT::kActorDied) == 120);
}

TEST("server trust: a death refused, or known already, costs nothing from the budget")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	std::vector<Protocol::ActorClaim> bobs;
	for (std::uint32_t i = 0; i < 40; ++i) {
		bobs.push_back({ 0x00200000 + i, Reason::kUnowned });
	}
	f.fake->Deliver(2, Claim(bobs));  // Bob's game runs these
	f.fake->Deliver(1, Death(NPC));
	Clear(f, { 1, 2 });

	for (int round = 0; round < 2; ++round) {
		DeliverAll(f, 1, Deaths(0x00200000, 40));  // not Alice's to report
		for (int i = 0; i < 20; ++i) {
			f.fake->Deliver(1, Death(NPC));  // dead already
		}
	}
	CHECK(Count(Received(f, 2), MT::kActorDied) == 0);
	DeliverAll(f, 1, Deaths(0x00100000, 59));  // one of her 60 went on NPC
	CHECK(Count(Received(f, 2), MT::kActorDied) == 59);
}

TEST("server trust: a joiner's deaths over the budget are not in the session the host restarts from")
{
	const auto path = Test::TempPath("f4mp-server", ".session").string();
	std::filesystem::remove(path);
	Server::Options options;
	options.sessionFile = path;
	{
		Fixture f{ options };
		REQUIRE(f.Join(1, Fixture::MakeHello("Mallory", 0xBAD)));
		DeliverAll(f, 1, Deaths(0x00100000, 200));  // every NPC around, as fast as it can
		Sync(f, 1);
	}  // the host quits: stopping saves

	Fixture f{ options };
	REQUIRE(f.Join(2, Fixture::MakeHello("Host")));
	const auto world = WorldStates(Received(f, 2));
	REQUIRE(world.size() == 1);
	CHECK(world[0].deadActors.size() == 60);
	std::filesystem::remove(path);
}

TEST("server trust: one player's companion claims are capped")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	std::vector<Protocol::ActorClaim> claims;
	for (std::uint32_t i = 0; i < 6; ++i) {
		claims.push_back({ 0x00020000 + i, Reason::kCompanion });
	}
	f.fake->Deliver(1, Claim(claims));
	const auto owners = Decoded(Received(f, 2), MT::kActorOwners, Protocol::DecodeOwners);
	std::size_t granted = 0;
	for (const auto& batch : owners) {
		granted += batch.size();
	}
	CHECK(granted == 4);
}

TEST("server trust: one player's container changes stop at their share of the table")
{
	Server::Options options;
	options.maxContainerChangesPerPlayer = 5;
	Fixture f{ options };
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	for (int i = 0; i < 8; ++i) {
		f.fake->Deliver(1, Container(CHEST, ITEM + i, 1));
	}
	CHECK(Count(Received(f, 2), MT::kContainerChanged) == 5);
	Clear(f, { 1 });
	f.fake->Deliver(2, Container(CHEST, ITEM, 1));  // Bob's share is his own
	CHECK(Count(Received(f, 1), MT::kContainerChanged) == 1);
}

TEST("server trust: a joiner is told where each dead NPC fell before the dead list")
{
	Fixture    f;
	JoinAs(f, 1, "Alice");
	Together(f, { 1 });
	Clear(f, { 1 });
	f.fake->Deliver(1, Protocol::Encode(Protocol::ActorDeath{ NPC, 0, true, 100.0f, 200.0f, 300.0f }, MT::kReportDeath));
	f.fake->Deliver(1, Death(NPC2));  // no place known
	Together(f, { 1 });
	Clear(f, { 1 });

	JoinAs(f, 2, "Bob");
	const auto packets = Received(f, 2);
	const auto deaths = Decoded(packets, MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].refId == NPC);
	CHECK(deaths[0].x == 100.0f);
	CHECK(deaths[0].z == 300.0f);
	std::size_t deathAt = 0, worldAt = 0;
	for (std::size_t i = 0; i < packets.size(); ++i) {
		if (packets[i][0] == Type(MT::kActorDied)) deathAt = i;
		if (packets[i][0] == Type(MT::kWorldState) && !worldAt) worldAt = i;
	}
	CHECK(deathAt < worldAt);
	const auto world = WorldStates(packets);
	REQUIRE(world.size() == 1);
	CHECK(world[0].deadActors.size() == 2);
}

// --- Host authority, end to end: what one player's game sends, through the real server, judged by the --
// --- rules the receiving game applies (src/game/RemoteEdits.h) -------------------------------------------

namespace
{
	// The receiving game's copies of a friend's builds, as WorkshopSync places and moves them: a new copy
	// starts at the game's own size, and each item the server passes on sets the size RemoteEdits::ScaleToApply
	// gives (nothing: left as it is).
	struct BuildsHere
	{
		std::map<std::uint32_t, float> sizes;  // ref -> our copy's size
		std::size_t                    rescaled = 0;

		void Apply(const Protocol::WorkshopItem& a_item)
		{
			const auto copy = sizes.find(a_item.refId);
			const float current = copy == sizes.end() ? 1.0f : copy->second;  // placed: the game's own size
			const auto  scale = RemoteEdits::ScaleToApply(a_item, current);
			rescaled += scale.has_value();
			sizes[a_item.refId] = scale.value_or(current);
		}

		void Handle(const Packets& a_packets)
		{
			for (const auto& item : Decoded(a_packets, MT::kWorkshopItem, Protocol::DecodeWorkshopItem)) {
				Apply(item);
			}
			for (const auto& batch : Decoded(a_packets, MT::kWorkshopItems, Protocol::DecodeWorkshopItems)) {
				for (const auto& item : batch) {
					Apply(item);
				}
			}
		}
	};

	Protocol::WorkshopItem SizedWall(std::uint32_t a_ref, float a_scale)
	{
		auto item = Wall(a_ref);
		item.scale = a_scale;
		return item;
	}
}

TEST("host authority: a friend's builds come back after a host restart at their own size, but none bigger than ten times or smaller than a tenth")
{
	const auto path = Test::TempPath("f4mp-server", ".session").string();
	std::filesystem::remove(path);
	Server::Options options;
	options.sessionFile = path;
	{
		Fixture f{ options };
		REQUIRE(f.Join(1, Fixture::MakeHello("Bob", 0xB0B)));
		f.fake->Deliver(1, Built(SizedWall(0xFF000071, 100.0f)));    // the most the protocol lets through: covers a town
		f.fake->Deliver(1, Built(SizedWall(0xFF000072, 0.0001f)));   // too small to see, or to shoot past
		f.fake->Deliver(1, Built(SizedWall(0xFF000073, 1.5f)));      // the workshop's own scaling
		f.fake->Deliver(1, Built(SizedWall(0xFF000074, 1.0f)));
		Sync(f, 1);
	}  // the host quits: stopping saves

	Fixture    f{ options };
	BuildsHere hostGame;
	REQUIRE(f.Join(2, Fixture::MakeHello("Host")));
	JoinAs(f, 1, "Bob", 0xB0B);
	hostGame.Handle(Received(f, 2));
	REQUIRE(hostGame.sizes.size() == 4);
	CHECK(hostGame.sizes.at(0xFF000071) == RemoteEdits::MAX_SCALE);
	CHECK(hostGame.sizes.at(0xFF000072) == RemoteEdits::MIN_SCALE);
	CHECK(hostGame.sizes.at(0xFF000073) == 1.5f);
	CHECK(hostGame.sizes.at(0xFF000074) == 1.0f);
	CHECK(hostGame.rescaled == 3);  // a copy at the game's own size is left alone

	// Bob moves them about: the honest one keeps its size with no rescale, the huge one stays capped.
	const auto before = hostGame.rescaled;
	f.fake->Deliver(1, Built(SizedWall(0xFF000073, 1.5f)));
	f.fake->Deliver(1, Built(SizedWall(0xFF000071, 100.0f)));
	f.fake->Deliver(1, Built(SizedWall(0xFF000074, 50.0f)));  // the plain one, blown up
	hostGame.Handle(Received(f, 2));
	CHECK(hostGame.sizes.at(0xFF000073) == 1.5f);
	CHECK(hostGame.sizes.at(0xFF000071) == RemoteEdits::MAX_SCALE);
	CHECK(hostGame.sizes.at(0xFF000074) == RemoteEdits::MAX_SCALE);
	CHECK(hostGame.rescaled == before + 1);
	std::filesystem::remove(path);
}

namespace
{
	// Outer radii of explosion records, as the receiving game reads them.
	constexpr float FRAG_RADIUS = 500.0f;
	constexpr float FAT_MAN_RADIUS = 850.0f;
	constexpr float NUKE_RADIUS = 3000.0f;  // nothing thrown is this big

	// What the receiving game standing at a_us does with each explosion the server passed on to it: the rule
	// WeaponFire's ApplyExplosion applies, with the radius of the explosion's record in that game.
	std::vector<RemoteEdits::Blast> BlastsAt(const Packets& a_packets, const RemoteEdits::Spot& a_us, float a_radius)
	{
		std::vector<RemoteEdits::Blast> out;
		for (const auto& explosion : Decoded(a_packets, MT::kExplosion, Protocol::DecodeExplosion)) {
			out.push_back(RemoteEdits::SetOff(RemoteEdits::SpotOf(explosion), a_us, a_radius));
		}
		return out;
	}
}

TEST("host authority: a friend's grenade into the fight beside you goes off in your game with friendly fire on or off, so the enemies there die for you too")
{
	// The host's game runs the raiders, so the joiner's game can't report their deaths: the relayed
	// explosion is the only thing that kills them in the host's game.
	for (const bool friendlyFire : { false, true }) {
		Server::Options options;
		options.friendlyFire = friendlyFire;
		Fixture    f{ options };
		const auto host = f.Join(1, Fixture::MakeHello("Host"));
		REQUIRE(host);
		CHECK(host->friendlyFire == friendlyFire);
		JoinAs(f, 2, "Bob");
		const RemoteEdits::Spot hostAt{ 0, 0x0000003C, 1000.0f, 1000.0f, 0.0f };
		f.fake->Deliver(1, StateAt(1, hostAt.x, hostAt.y));
		f.fake->Deliver(2, StateAt(1, 1500.0f, 1000.0f));  // Bob stands 500 away
		f.fake->Deliver(2, Throw());
		Clear(f, { 1, 2 });

		f.fake->Deliver(2, ExplosionAt(1050.0f, 1000.0f, 0.0f));  // into the raiders at the host's feet
		f.fake->Deliver(2, ExplosionAt(1000.0f, 1300.0f, 0.0f));  // into the one biting the host's dog, 300 from the host
		f.fake->Deliver(2, ExplosionAt(2400.0f, 1000.0f, 0.0f));  // past the host, 1400 away
		const auto blasts = BlastsAt(Received(f, 1), hostAt, FRAG_RADIUS);
		REQUIRE(blasts.size() == 3);
		for (const auto blast : blasts) {
			CHECK(blast == RemoteEdits::Blast::kSetOff);
		}
		// A Fat Man's shell is thrown too.
		f.fake->Deliver(2, ExplosionAt(1200.0f, 1000.0f, 0.0f, 0x000E98F0));
		const auto shell = BlastsAt(Received(f, 1), hostAt, FAT_MAN_RADIUS);
		REQUIRE(shell.size() == 1);
		CHECK(shell[0] == RemoteEdits::Blast::kSetOff);
	}
}

TEST("host authority: a friend's game reporting a nuke-sized blast, or one somewhere you are not, sets nothing off in yours")
{
	Fixture    f;
	const auto host = f.Join(1, Fixture::MakeHello("Host"));
	REQUIRE(host);
	JoinAs(f, 2, "Bob");
	const RemoteEdits::Spot hostAt{ 0, 0x0000003C, 0.0f, 3000.0f, 0.0f };
	f.fake->Deliver(1, StateAt(1, hostAt.x, hostAt.y));
	f.fake->Deliver(2, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, Throw());
	Clear(f, { 1, 2 });

	f.fake->Deliver(2, ExplosionAt(0.0f, 2000.0f, 0.0f, 0x000E98F0));  // after a throw and near Bob: the server passes it on
	auto blasts = BlastsAt(Received(f, 1), hostAt, NUKE_RADIUS);
	REQUIRE(blasts.size() == 1);
	CHECK(blasts[0] == RemoteEdits::Blast::kNotThrown);

	// The same numbers inside a building are nowhere near the host, who is outdoors.
	f.fake->Deliver(2, Protocol::Encode(Protocol::Explosion{ 0, 0x0001D2EE, 0.0f, 3000.0f, 0.0f, 0x0001F00D, 0 }, MT::kReportExplosion));
	blasts = BlastsAt(Received(f, 1), hostAt, FRAG_RADIUS);
	REQUIRE(blasts.size() == 1);
	CHECK(blasts[0] == RemoteEdits::Blast::kAway);
}

TEST("host authority: a friend's game making up grenades at your feet sets off no more than the joiners' budget, however often it rejoins")
{
	Fixture    f;
	const auto host = f.Join(1, Fixture::MakeHello("Host"));
	REQUIRE(host);
	const RemoteEdits::Spot hostAt{ 0, 0x0000003C, 3000.0f, 0.0f, 0.0f };
	f.fake->Deliver(1, StateAt(1, hostAt.x, hostAt.y));
	const auto  start = std::chrono::steady_clock::now();
	std::size_t setOff = 0;
	for (PeerId mallory = 2; mallory < 10; ++mallory) {  // she leaves and comes back, as someone new each time
		REQUIRE(f.Join(mallory, Fixture::MakeHello("Mallory", 0x0BAD0000 + mallory)));
		f.fake->Deliver(mallory, StateAt(1, 0.0f, 0.0f));
		for (int i = 0; i < 20; ++i) {
			f.fake->Deliver(mallory, Throw());
			f.fake->Deliver(mallory, ExplosionAt(hostAt.x, hostAt.y, 0.0f));
		}
		f.fake->Drop(mallory);  // handled after her explosions: the server takes what comes in order
	}
	for (const auto blast : BlastsAt(Received(f, 1), hostAt, FRAG_RADIUS)) {  // one look: a sync is answered 10 times a second at most
		setOff += blast == RemoteEdits::Blast::kSetOff;
	}
	// Each comes with 16 of its own, but all joiners share room for every seat's at once (4 x 16, so that what the others
	// spend never drops a report a game sent: RemoteEdits::ReportGate): not 16 for every rejoin.
	const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	CHECK(setOff >= 64);
	CHECK(setOff <= 64 + static_cast<std::size_t>(16.0 * seconds) + 1);
}

namespace
{
	constexpr std::uint32_t CORVEGA_INSIDE = 0x0001F00D;  // an interior cell
	constexpr std::uint32_t BOSS = 0x0001F0B5;            // a unique character of the main story, inside it
	constexpr std::uint32_t RAIDER = 0x0001F0A1;          // one of his raiders
	const RemoteEdits::Spot BOSS_HERE{ CORVEGA_INSIDE, 0, 1200.0f, -300.0f, 0.0f };  // where our copy of him stands
	const RemoteEdits::Spot RAIDER_HERE{ CORVEGA_INSIDE, 0, 900.0f, 100.0f, 0.0f };
	const RemoteEdits::Spot BESIDE_BOSS{ CORVEGA_INSIDE, 0, 1100.0f, -200.0f, 0.0f };
	const RemoteEdits::Spot OUT_FRONT{ 0, 0x0000003C, 5000.0f, 5000.0f, 0.0f };
	const RemoteEdits::Spot ACROSS_THE_MAP{ 0, 0x0000003C, -60000.0f, 80000.0f, 0.0f };
	constexpr FoundDead::Npc UNIQUE{ .unique = true };
	constexpr FoundDead::Npc GENERIC{};

	// What a game has heard of where each other player is: the states the server passed on to it.
	using Heard = std::map<std::uint32_t, RemoteEdits::Spot>;

	void Note(Heard& a_heard, const std::vector<std::uint8_t>& a_packet)
	{
		const auto batch = Protocol::DecodePlayerStates(a_packet);
		REQUIRE(batch);
		for (const auto& entry : batch->players) {
			a_heard[entry.playerId] = RemoteEdits::SpotOf(entry.state);
		}
	}

	std::vector<std::uint8_t> StateOf(const RemoteEdits::Spot& a_at)
	{
		static std::uint32_t sequence = 0;
		Protocol::PlayerState state;
		state.sequence = ++sequence;
		state.cell = a_at.cell;
		state.worldspace = a_at.worldspace;
		state.x = a_at.x, state.y = a_at.y, state.z = a_at.z;
		return Protocol::Encode(state);
	}

	// Hands what the server sends a_peer to a_handle, in order, until a_done() or half a minute passes.
	template <class Handle, class Done>
	void Pump(Fixture& a_f, PeerId a_peer, Handle&& a_handle, Done&& a_done)
	{
		const auto deadline = std::chrono::steady_clock::now() + 30s;
		while (!a_done() && std::chrono::steady_clock::now() < deadline) {
			a_handle(a_f.fake->Take(a_peer));
			std::this_thread::sleep_for(10ms);
		}
		REQUIRE(a_done());
	}

	// Player a_id (on a_peer) says where they stand; returns once the server has passed it on to a_watcher.
	void Stand(Fixture& a_f, PeerId a_peer, std::uint32_t a_id, const RemoteEdits::Spot& a_at, PeerId a_watcher, Heard& a_heard)
	{
		a_f.fake->Deliver(a_peer, StateOf(a_at));
		Pump(
			a_f, a_watcher,
			[&](const Packets& a_packets) {
				for (const auto& packet : a_packets) {
					if (Protocol::PeekType(packet) == MT::kPlayerStates) {
						Note(a_heard, packet);
					}
				}
			},
			[&] { return a_heard.contains(a_id) && a_heard[a_id].x == a_at.x && a_heard[a_id].cell == a_at.cell; });
	}

	// The receiving game, as far as other players' deaths go: what it has heard of where each player is (the
	// states the server passes on), its loaded copies, and the real DeathReports judging each death as it
	// comes and again on every frame after, as WorldSync does. The test moves its clock.
	struct DeathsHere
	{
		bool                                           sharedStory = false;
		Heard                                          heard;
		std::map<std::uint32_t, DeathReports::Copy>    loaded;  // our copies, by ref
		std::set<std::uint32_t>                        dead, killed, keptAlive;
		std::map<std::uint32_t, DeathReports::Verdict> firstVerdict;  // when each death was first judged
		DeathReports::Clock::time_point                now{ std::chrono::hours(1) };
		DeathReports::Book                             book{ [this](std::uint32_t a_player) -> std::optional<RemoteEdits::Spot> {
			const auto it = heard.find(a_player);
			return it == heard.end() ? std::nullopt : std::optional{ it->second };
		} };

		// WorldSync's TryKill past the game's own checks: our copy must be loaded, then the judge decides.
		bool TryKill(std::uint32_t a_ref, const DeathReports::Report& a_report)
		{
			const auto copy = loaded.find(a_ref);
			if (copy == loaded.end()) {
				return false;
			}
			const auto verdict = book.Judge(sharedStory, a_report, copy->second, now);
			firstVerdict.try_emplace(a_ref, verdict);
			switch (verdict) {
			case DeathReports::Verdict::kKill:
				killed.insert(a_ref);
				return true;
			case DeathReports::Verdict::kKeepAlive:
				keptAlive.insert(a_ref);
				dead.erase(a_ref);
				return true;
			default:
				return false;
			}
		}

		void Take(std::uint32_t a_ref, const DeathReports::Report& a_report)
		{
			if (dead.insert(a_ref).second && !TryKill(a_ref, a_report)) {
				book.Hold(a_ref, a_report);
			}
		}

		// What the server sent, in the order it sent it (as Session hands it on); then a frame.
		void Handle(const Packets& a_packets)
		{
			for (const auto& packet : a_packets) {
				if (Protocol::PeekType(packet) == MT::kPlayerStates) {
					Note(heard, packet);
				} else if (Protocol::PeekType(packet) == MT::kActorDied) {
					const auto death = Protocol::DecodeActorDeath(packet);
					REQUIRE(death);
					Take(death->refId, book.Received(*death, now));
				} else if (Protocol::PeekType(packet) == MT::kWorldState) {
					const auto world = Protocol::DecodeWorldState(packet);
					REQUIRE(world);
					for (const auto ref : world->deadActors) {
						Take(ref, DeathReports::Book::Replayed(now));
					}
				}
			}
			Frame();
		}

		void Frame()
		{
			book.Retry([this](std::uint32_t a_ref, const DeathReports::Report& a_report) { return TryKill(a_ref, a_report); });
		}

		bool Judged(std::uint32_t a_ref) const { return killed.contains(a_ref) || keptAlive.contains(a_ref); }
	};

	auto Handler(DeathsHere& a_game)
	{
		return [&a_game](const Packets& a_packets) { a_game.Handle(a_packets); };
	}
}

TEST("host authority: a boss killed by a friend beside him dies in your game too, even while you wait outside")
{
	Fixture    f;
	const auto host = f.Join(1, Fixture::MakeHello("Host"));
	REQUIRE(host);
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(2, Claim({ { BOSS, Reason::kUnowned }, { RAIDER, Reason::kUnowned } }));  // Bob's game runs the fight inside
	Clear(f, { 1, 2 });
	DeathsHere hostGame;
	hostGame.sharedStory = host->sharedStory;
	f.fake->Deliver(1, StateOf(OUT_FRONT));  // the host waits out front: the boss isn't loaded in their game
	f.fake->Deliver(2, StateOf(BESIDE_BOSS));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.heard.contains(bob); });
	f.fake->Deliver(2, DeathAt(BOSS, true, 1150.0f));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.book.Size() == 1; });  // held until the boss loads

	// Bob walks off; much later the host goes in, and the boss loads.
	f.fake->Deliver(2, StateOf(ACROSS_THE_MAP));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.heard[bob].x == ACROSS_THE_MAP.x; });
	hostGame.now += 30s;
	hostGame.loaded[BOSS] = { UNIQUE, BOSS_HERE };
	hostGame.Frame();
	CHECK(hostGame.killed.contains(BOSS));  // where Bob was when he reported it counts
	CHECK(hostGame.book.Empty());
}

TEST("host authority: a boss a friend kills just after walking in dies in your game, though the death overtakes their steps")
{
	Fixture    f;
	const auto host = f.Join(1, Fixture::MakeHello("Host"));
	REQUIRE(host);
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(2, Claim(BOSS));
	Clear(f, { 1, 2 });
	DeathsHere hostGame;
	hostGame.loaded[BOSS] = { UNIQUE, BOSS_HERE };  // the host is inside already
	f.fake->Deliver(2, StateOf(OUT_FRONT));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.heard.contains(bob); });

	// Bob runs in and kills him at once. The death goes out reliably and at once, his position with the next
	// batch of states: the death reaches the host first.
	f.fake->Deliver(2, DeathAt(BOSS, true, 1150.0f));
	f.fake->Deliver(2, StateOf(BESIDE_BOSS));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.firstVerdict.contains(BOSS); });
	CHECK(hostGame.firstVerdict.at(BOSS) == DeathReports::Verdict::kWait);
	CHECK(!hostGame.keptAlive.contains(BOSS));

	hostGame.now += 500ms;
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.Judged(BOSS); });
	CHECK(hostGame.killed.contains(BOSS));
}

TEST("host authority: a boss a friend kills beside him after their steps arrived dies in your game at once")
{
	Fixture    f;
	const auto host = f.Join(1, Fixture::MakeHello("Host"));
	REQUIRE(host);
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(2, Claim(BOSS));
	Clear(f, { 1, 2 });
	DeathsHere hostGame;
	hostGame.loaded[BOSS] = { UNIQUE, BOSS_HERE };
	f.fake->Deliver(2, StateOf(BESIDE_BOSS));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.heard.contains(bob); });
	f.fake->Deliver(2, DeathAt(BOSS, true, 1150.0f));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.firstVerdict.contains(BOSS); });
	CHECK(hostGame.firstVerdict.at(BOSS) == DeathReports::Verdict::kKill);
}

TEST("host authority: a friend's game reporting a story character dead from nowhere near leaves it alive in yours, shared story or not, but not a raider")
{
	for (const bool shared : { false, true }) {
		Server::Options options;
		options.sharedStory = shared;
		Fixture    f{ options };
		const auto host = f.Join(1, Fixture::MakeHello("Host"));
		REQUIRE(host);
		const auto mallory = JoinAs(f, 2, "Mallory");
		const auto bob = JoinAs(f, 3, "Bob");
		Clear(f, { 1, 2, 3 });
		DeathsHere hostGame;
		hostGame.sharedStory = host->sharedStory;
		hostGame.loaded[BOSS] = { UNIQUE, BOSS_HERE };
		hostGame.loaded[RAIDER] = { GENERIC, RAIDER_HERE };
		// She was inside a moment ago (the server still counts her near it), and fast-travelled across the map.
		f.fake->Deliver(2, StateOf(BESIDE_BOSS));
		f.fake->Deliver(2, StateOf(ACROSS_THE_MAP));
		f.fake->Deliver(3, StateOf(BESIDE_BOSS));
		Pump(f, 1, Handler(hostGame), [&] { return hostGame.heard.contains(mallory) && hostGame.heard[mallory].x == ACROSS_THE_MAP.x && hostGame.heard.contains(bob); });

		// Nobody runs either, so the server takes the report from anyone near. She names Bob, who stands beside
		// the boss, as the reporter: the server says who it really came from.
		f.fake->Deliver(2, Protocol::Encode(Protocol::ActorDeath{ BOSS, bob, true, 1200.0f, 0.0f, 0.0f }, MT::kReportDeath));
		f.fake->Deliver(2, DeathAt(RAIDER, true, 900.0f));
		Pump(f, 1, Handler(hostGame), [&] { return hostGame.firstVerdict.size() == 2; });
		CHECK(hostGame.killed.contains(RAIDER));
		CHECK(hostGame.firstVerdict.at(BOSS) == DeathReports::Verdict::kWait);

		// Her position doesn't catch up with her claim: the boss lives on, for good. With a shared story too: only the
		// host's game speaks for the story from anywhere (a modified game's way to kill every quest giver).
		hostGame.now += DeathReports::CATCH_UP;
		hostGame.Frame();
		CHECK(!hostGame.killed.contains(BOSS));
		CHECK(hostGame.keptAlive.contains(BOSS));
		CHECK(hostGame.book.Empty());
		Stand(f, 2, mallory, BESIDE_BOSS, 1, hostGame.heard);  // walking over now changes nothing
		hostGame.Frame();
		CHECK(!hostGame.killed.contains(BOSS));
	}
}

TEST("host authority: after loading a save from before the fight, a boss you both watched die is alive again in your own story, and dead in a shared one")
{
	// The session keeps who died, not who saw it: a replay names no reporter, so in your own story its
	// characters are your save's to decide. Generic enemies stay dead either way.
	for (const bool shared : { false, true }) {
		Server::Options options;
		options.sharedStory = shared;
		Fixture    f{ options };
		const auto host = f.Join(1, Fixture::MakeHello("Host"));
		REQUIRE(host);
		const auto bob = JoinAs(f, 2, "Bob");
		f.fake->Deliver(2, Claim({ { BOSS, Reason::kUnowned }, { RAIDER, Reason::kUnowned } }));
		Clear(f, { 1, 2 });
		DeathsHere hostGame;
		hostGame.sharedStory = host->sharedStory;
		hostGame.loaded[BOSS] = { UNIQUE, BOSS_HERE };
		hostGame.loaded[RAIDER] = { GENERIC, RAIDER_HERE };
		f.fake->Deliver(1, StateOf(BESIDE_BOSS));
		f.fake->Deliver(2, StateOf(BESIDE_BOSS));
		Pump(f, 1, Handler(hostGame), [&] { return hostGame.heard.contains(bob); });
		f.fake->Deliver(2, DeathAt(BOSS, true, 1200.0f));
		f.fake->Deliver(2, DeathAt(RAIDER, true, 900.0f));
		Pump(f, 1, Handler(hostGame), [&] { return hostGame.killed.size() == 2; });  // both die as they watch

		// The host loads a save from before the fight: a fresh game with both alive, and the session's dead
		// replayed to it.
		DeathsHere reloaded;
		reloaded.sharedStory = host->sharedStory;
		reloaded.loaded = hostGame.loaded;
		f.fake->Deliver(1, Protocol::Encode(Protocol::WorldRequest{ host->sessionId, 0 }));
		Pump(f, 1, Handler(reloaded), [&] { return reloaded.Judged(BOSS) && reloaded.Judged(RAIDER); });
		CHECK(reloaded.killed.contains(RAIDER));
		CHECK(reloaded.killed.contains(BOSS) == shared);
		CHECK(reloaded.keptAlive.contains(BOSS) == !shared);
	}
}

namespace
{
	constexpr std::uint32_t DOGMEAT = 0x0001D162;
	constexpr std::uint32_t SETTLER = 0x0001D1A0;  // a generic settler at a settlement

	std::vector<std::uint8_t> NpcAt(std::uint32_t a_ref, const RemoteEdits::Spot& a_at)
	{
		Protocol::ActorState state;
		state.refId = a_ref;
		state.cell = a_at.cell;
		state.worldspace = a_at.worldspace;
		state.x = a_at.x, state.y = a_at.y, state.z = a_at.z;
		return Protocol::Encode(std::vector<Protocol::ActorState>{ state }, MT::kActorStates);
	}

	// The receiving game's NpcSync, as far as moving a friend's NPC to where their game has it goes: who runs
	// each NPC (the owners the server sends), the last state each player sent, and for each NPC position the
	// server passes on, whether ours is brought there (RemoteEdits::OwnerBeside, as BringIn and the bring-over
	// of a far mirror ask it).
	struct MovesHere
	{
		std::map<std::uint32_t, std::uint32_t>         owners;
		std::map<std::uint32_t, Protocol::PlayerState> lastStates;
		std::vector<std::pair<std::uint32_t, bool>>    brought;  // (NPC, brought to where its owner's game has it), in order

		void Handle(const Packets& a_packets)
		{
			for (const auto& packet : a_packets) {
				if (Protocol::PeekType(packet) == MT::kActorOwners) {
					const auto batch = Protocol::DecodeOwners(packet);
					REQUIRE(batch);
					for (const auto& entry : *batch) {
						if (entry.playerId == 0) {
							owners.erase(entry.refId);
						} else {
							owners[entry.refId] = entry.playerId;
						}
					}
				} else if (Protocol::PeekType(packet) == MT::kPlayerStates) {
					const auto batch = Protocol::DecodePlayerStates(packet);
					REQUIRE(batch);
					for (const auto& entry : batch->players) {
						lastStates[entry.playerId] = entry.state;
					}
				} else if (Protocol::PeekType(packet) == MT::kActorStatesRelay) {
					const auto states = Protocol::DecodeActorStates(packet);
					REQUIRE(states);
					for (const auto& state : *states) {
						const auto owner = owners.find(state.refId);
						const auto lastState = [this](std::uint32_t a_player) -> std::optional<Protocol::PlayerState> {
							const auto it = lastStates.find(a_player);
							return it == lastStates.end() ? std::nullopt : std::optional{ it->second };
						};
						brought.emplace_back(state.refId, RemoteEdits::OwnerBeside(lastState, owner == owners.end() ? 0 : owner->second, state));
					}
				}
			}
		}

		// The verdicts since the last call.
		std::vector<std::pair<std::uint32_t, bool>> Take() { return std::exchange(brought, {}); }
	};

	auto Handler(MovesHere& a_game)
	{
		return [&a_game](const Packets& a_packets) { a_game.Handle(a_packets); };
	}

	const RemoteEdits::Spot HOST_AT{ 0, 0x0000003C, 5000.0f, 5000.0f, 0.0f };
	const RemoteEdits::Spot BESIDE_HOST{ 0, 0x0000003C, 5100.0f, 5000.0f, 0.0f };
}

TEST("host authority: a friend's companion walks in beside them, even when its steps arrive before theirs, but is never pulled to you on their game's word alone")
{
	Fixture    f;
	const auto host = f.Join(1, Fixture::MakeHello("Host"));
	REQUIRE(host);
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	MovesHere hostGame;
	f.fake->Deliver(2, Claim(DOGMEAT, Reason::kCompanion));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.owners.contains(DOGMEAT); });
	CHECK(hostGame.owners.at(DOGMEAT) == bob);

	// Bob walks up to the host with his dog at heel; the dog's position comes before his (positions of NPCs
	// go out as they come, players' with the next batch). Not moved yet; the next one, once his has come, is.
	f.fake->Deliver(2, NpcAt(DOGMEAT, BESIDE_HOST));
	f.fake->Deliver(2, StateOf({ 0, 0x0000003C, 5300.0f, 5100.0f, 0.0f }));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.brought.size() == 1 && hostGame.lastStates.contains(bob); });
	auto brought = hostGame.Take();
	CHECK(!brought[0].second);
	f.fake->Deliver(2, NpcAt(DOGMEAT, BESIDE_HOST));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.brought.size() == 1; });
	CHECK(hostGame.Take()[0].second);

	// Bob is across the map, and his game says the dog stands next to the host.
	f.fake->Deliver(2, StateOf(ACROSS_THE_MAP));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.lastStates[bob].x == ACROSS_THE_MAP.x; });
	f.fake->Deliver(2, NpcAt(DOGMEAT, BESIDE_HOST));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.brought.size() == 1; });
	CHECK(!hostGame.Take()[0].second);

	// Carol doesn't run the dog: her positions for it never reach the host.
	f.fake->Deliver(3, NpcAt(DOGMEAT, BESIDE_HOST));
	hostGame.Handle(Received(f, 1));
	CHECK(hostGame.brought.empty());
}

TEST("host authority: when a friend's companion changes hands, it follows its new owner's stand-in, not the old one's")
{
	Fixture    f;
	const auto host = f.Join(1, Fixture::MakeHello("Host"));
	REQUIRE(host);
	const auto bob = JoinAs(f, 2, "Bob");
	const auto carol = JoinAs(f, 3, "Carol");
	MovesHere hostGame;
	f.fake->Deliver(2, StateOf(BESIDE_HOST));
	f.fake->Deliver(3, StateOf(ACROSS_THE_MAP));
	f.fake->Deliver(2, Claim(DOGMEAT, Reason::kCompanion));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.owners.contains(DOGMEAT) && hostGame.lastStates.contains(carol); });

	// Bob lets the dog go and Carol recruits it, far away: positions beside Bob and the host now move nothing.
	f.fake->Deliver(2, Release(DOGMEAT));
	f.fake->Deliver(3, Claim(DOGMEAT, Reason::kCompanion));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.owners.contains(DOGMEAT) && hostGame.owners.at(DOGMEAT) == carol; });
	f.fake->Deliver(3, NpcAt(DOGMEAT, BESIDE_HOST));
	f.fake->Deliver(2, NpcAt(DOGMEAT, BESIDE_HOST));  // no longer Bob's to send
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.brought.size() == 1; });
	auto brought = hostGame.Take();
	CHECK(!brought[0].second);
	CHECK(hostGame.lastStates.at(bob).x == BESIDE_HOST.x);

	// Beside Carol, it is.
	f.fake->Deliver(3, NpcAt(DOGMEAT, { 0, 0x0000003C, ACROSS_THE_MAP.x + 200.0f, ACROSS_THE_MAP.y, 0.0f }));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.brought.size() == 1; });
	CHECK(hostGame.Take()[0].second);
}

TEST("host authority: a settler a friend's game moved far from them is not pulled across your settlement; it runs its own AI in yours until they come")
{
	// The bring-over of a far mirror asks the same question of every NPC a friend's game runs, not only
	// companions: their game moving one somewhere they are not is only their word for it.
	Fixture    f;
	const auto host = f.Join(1, Fixture::MakeHello("Host"));
	REQUIRE(host);
	const auto bob = JoinAs(f, 2, "Bob");
	MovesHere hostGame;
	f.fake->Deliver(2, StateOf({ 0, 0x0000003C, 20000.0f, 5000.0f, 0.0f }));  // Bob at the far end of the settlement
	f.fake->Deliver(2, Claim(SETTLER));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.owners.contains(SETTLER) && hostGame.lastStates.contains(bob); });
	f.fake->Deliver(2, NpcAt(SETTLER, BESIDE_HOST));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.brought.size() == 1; });
	CHECK(!hostGame.Take()[0].second);

	f.fake->Deliver(2, StateOf(HOST_AT));  // Bob walks over: now it is brought over beside him
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.lastStates[bob].x == HOST_AT.x; });
	f.fake->Deliver(2, NpcAt(SETTLER, BESIDE_HOST));
	Pump(f, 1, Handler(hostGame), [&] { return hostGame.brought.size() == 1; });
	CHECK(hostGame.Take()[0].second);
}

TEST("host authority: a friend who asks to look like any NPC but a settler is shown as your own default, even after rejoining with that look")
{
	constexpr std::uint32_t SOME_NPC = 0x0024A381;  // an ordinary, non-unique NPC with scripts of its own
	Fixture f;
	const auto host = f.Join(1, Fixture::MakeHello("Host"));  // no look picked: everyone's own default
	REQUIRE(host);
	auto bobHello = Fixture::MakeHello("Bob", 0xB0B);
	bobHello.appearance = SOME_NPC;
	const auto bob = f.Join(2, bobHello);
	REQUIRE(bob);
	auto carolHello = Fixture::MakeHello("Carol");
	carolHello.appearance = RemoteEdits::MALE_SETTLER;
	const auto carol = f.Join(3, carolHello);
	REQUIRE(carol);

	// Each game places a stand-in from the PlayerJoined the server sent it, by its own ini: the host's default
	// is the female settler, Bob's too, Carol's is that same NPC Bob asked for. (0: the game's own default.)
	const std::map<PeerId, std::uint32_t> defaults{ { 1, RemoteEdits::FEMALE_SETTLER }, { 2, RemoteEdits::FEMALE_SETTLER }, { 3, SOME_NPC } };
	std::map<std::pair<PeerId, std::uint32_t>, std::uint32_t> placed;  // (watcher, player) -> the look placed
	const auto watch = [&](PeerId a_peer) {
		for (const auto& joined : Decoded(Received(f, a_peer), MT::kPlayerJoined, Protocol::DecodePlayerJoined)) {
			placed[{ a_peer, joined.playerId }] = RemoteEdits::LookToPlace(joined.appearance, defaults.at(a_peer));
		}
	};
	for (const auto& [peer, localDefault] : defaults) {
		watch(peer);
	}
	CHECK(placed.size() == 6);
	CHECK(placed.at({ 1, bob->playerId }) == 0);  // the host sees Bob as its default, the female settler
	CHECK(placed.at({ 1, carol->playerId }) == RemoteEdits::MALE_SETTLER);
	CHECK(placed.at({ 2, carol->playerId }) == RemoteEdits::MALE_SETTLER);
	CHECK(placed.at({ 3, bob->playerId }) == SOME_NPC);  // Carol's own stand-ins are that NPC anyway
	CHECK(placed.at({ 2, host->playerId }) == 0);        // the host picked nothing
	CHECK(placed.at({ 3, host->playerId }) == 0);

	// Bob leaves and comes back asking for a unique character this time: still the host's default.
	f.fake->Drop(2);
	Sync(f, 1);
	bobHello.appearance = 0x0001A4D7;
	REQUIRE(f.Join(4, bobHello));
	watch(1);
	CHECK(placed.at({ 1, bob->playerId }) == 0);
}

TEST("shared workshop: a friend's request goes to the host's own game alone and the host's answer back to the asker alone; the server refuses with no host's game, the host's own, or the rule off")
{
	using Why = Protocol::WorkshopAnswer::Why;
	namespace Op = Protocol::WorkshopRequestOp;
	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t LAMP = 0x000560DF;
	constexpr std::uint32_t MADE = 0xFF000123;
	const auto requests = [](const Packets& a_packets) { return Decoded(a_packets, MT::kWorkshopRequest, Protocol::DecodeWorkshopRequest); };
	const auto answers = [](const Packets& a_packets) { return Decoded(a_packets, MT::kWorkshopAnswer, Protocol::DecodeWorkshopAnswer); };
	const auto build = [&](std::uint32_t a_seq) {
		return Protocol::Encode(Protocol::WorkshopRequest{ 0, a_seq, Op::kBuild, BENCH, LAMP, { 1.0f, 2.0f, 3.0f }, {}, 1.0f, 0, 0 }, MT::kReportWorkshopRequest);
	};
	{
		Server::Options options;
		options.hostIdentity = 0x4242;
		Fixture f{ options };
		f.fake->SetLocal(1);
		const auto host = JoinAs(f, 1, "Host", 0x4242);
		const auto alice = JoinAs(f, 2, "Alice");
		JoinAs(f, 3, "Carol");
		Clear(f, { 1, 2, 3 });

		// Alice's request reaches the host's game alone, named as hers; nobody else hears it, and she gets no answer yet.
		f.fake->Deliver(2, build(5));
		const auto heard = requests(Received(f, 1));
		REQUIRE(heard.size() == 1);
		CHECK(heard[0].playerId == alice);
		CHECK(heard[0].seq == 5);
		CHECK(heard[0].workshop == BENCH);
		CHECK(heard[0].base == LAMP);
		CHECK(Count(Received(f, 3), MT::kWorkshopRequest) == 0);
		CHECK(Count(Received(f, 2), MT::kWorkshopRequest) == 0);
		CHECK(answers(Received(f, 2)).empty());

		// The host's answer goes to Alice alone, named as the host's; Carol's "answer" (not the host's game) goes nowhere.
		f.fake->Deliver(3, Protocol::Encode(Protocol::WorkshopAnswer{ 5, alice, Op::kBuild, Why::kApplied, BENCH, MADE }, MT::kReportWorkshopAnswer));
		Sync(f, 3);
		CHECK(answers(Received(f, 2)).empty());
		f.fake->Deliver(1, Protocol::Encode(Protocol::WorkshopAnswer{ 5, alice, Op::kBuild, Why::kApplied, BENCH, MADE }, MT::kReportWorkshopAnswer));
		const auto answered = answers(Received(f, 2));
		REQUIRE(answered.size() == 1);
		CHECK(answered[0].seq == 5);
		CHECK(answered[0].playerId == host);
		CHECK(answered[0].why == Why::kApplied);
		CHECK(answered[0].refId == MADE);
		CHECK(answered[0].workshop == BENCH);
		CHECK(Count(Received(f, 3), MT::kWorkshopAnswer) == 0);
		CHECK(Count(Received(f, 1), MT::kWorkshopAnswer) == 0);

		// A store (and a scrap) is relayed the same way, its target with it: the server reads none of the op's own fields.
		Clear(f, { 1, 2, 3 });
		f.fake->Deliver(2, Protocol::Encode(Protocol::WorkshopRequest{ 0, 9, Op::kStore, BENCH, 0, {}, {}, 1.0f, 0, 0, MADE }, MT::kReportWorkshopRequest));
		const auto stores = requests(Received(f, 1));
		REQUIRE(stores.size() == 1);
		CHECK(stores[0].playerId == alice);
		CHECK(stores[0].seq == 9);
		CHECK(stores[0].op == Op::kStore);
		CHECK(stores[0].target == MADE);
		CHECK(Count(Received(f, 3), MT::kWorkshopRequest) == 0);
		f.fake->Deliver(1, Protocol::Encode(Protocol::WorkshopAnswer{ 9, alice, Op::kStore, Why::kApplied, BENCH, MADE }, MT::kReportWorkshopAnswer));
		const auto storeAnswers = answers(Received(f, 2));
		REQUIRE(storeAnswers.size() == 1);
		CHECK(storeAnswers[0].op == Op::kStore);
		CHECK(storeAnswers[0].refId == MADE);

		// A move too, with where the piece should stand, and a refusal of it comes back with its reason.
		Clear(f, { 1, 2, 3 });
		f.fake->Deliver(2, Protocol::Encode(Protocol::WorkshopRequest{ 0, 10, Op::kMove, BENCH, 0, { 64.0f, -32.0f, 8.0f }, { 0.0f, 0.0f, 1.0f }, 1.0f, 0, 0, MADE }, MT::kReportWorkshopRequest));
		const auto moves = requests(Received(f, 1));
		REQUIRE(moves.size() == 1);
		CHECK(moves[0].playerId == alice);
		CHECK(moves[0].seq == 10);
		CHECK(moves[0].op == Op::kMove);
		CHECK(moves[0].target == MADE);
		CHECK(moves[0].position[0] == 64.0f);
		CHECK(moves[0].position[1] == -32.0f);
		CHECK(moves[0].rotation[2] == 1.0f);
		CHECK(Count(Received(f, 3), MT::kWorkshopRequest) == 0);
		f.fake->Deliver(1, Protocol::Encode(Protocol::WorkshopAnswer{ 10, alice, Op::kMove, Why::kPieceWired, BENCH, 0 }, MT::kReportWorkshopAnswer));
		const auto moveAnswers = answers(Received(f, 2));
		REQUIRE(moveAnswers.size() == 1);
		CHECK(moveAnswers[0].op == Op::kMove);
		CHECK(moveAnswers[0].why == Why::kPieceWired);
		CHECK(moveAnswers[0].refId == 0);
		// A repair too, and the host's refusal for what its workbench lacks comes back to the one who asked. A second of the
		// server's clock first: each Received asks a heartbeat, and the server answers ten a player in a second.
		f.Advance(std::chrono::seconds{ 1 });
		Clear(f, { 1, 2, 3 });
		f.fake->Deliver(2, Protocol::Encode(Protocol::WorkshopRequest{ 0, 10, Op::kRepair, BENCH, 0, {}, {}, 1.0f, 0, 0, MADE }, MT::kReportWorkshopRequest));
		const auto repairs = requests(Received(f, 1));
		REQUIRE(repairs.size() == 1);
		CHECK(repairs[0].playerId == alice);
		CHECK(repairs[0].seq == 10);
		CHECK(repairs[0].op == Op::kRepair);
		CHECK(repairs[0].target == MADE);
		CHECK(Count(Received(f, 3), MT::kWorkshopRequest) == 0);
		f.fake->Deliver(1, Protocol::Encode(Protocol::WorkshopAnswer{ 10, alice, Op::kRepair, Why::kNoMaterials, BENCH, 0 }, MT::kReportWorkshopAnswer));
		const auto repairAnswers = answers(Received(f, 2));
		REQUIRE(repairAnswers.size() == 1);
		CHECK(repairAnswers[0].op == Op::kRepair);
		CHECK(repairAnswers[0].why == Why::kNoMaterials);
		CHECK(repairAnswers[0].refId == 0u);
		// A job for one of the host's settlers is relayed the same way, the settler and the piece with it, to the host's
		// game only; its refusal goes back to the asker alone. Another second of the server's clock first, as for the repair.
		f.Advance(std::chrono::seconds{ 1 });
		Clear(f, { 1, 2, 3 });
		f.fake->Deliver(2, Protocol::Encode(Protocol::WorkshopRequest{ 0, 10, Op::kAssign, BENCH, 0, {}, {}, 1.0f, 0, 0, MADE, NPC }, MT::kReportWorkshopRequest));
		const auto assigns = requests(Received(f, 1));
		REQUIRE(assigns.size() == 1);
		CHECK(assigns[0].playerId == alice);
		CHECK(assigns[0].seq == 10);
		CHECK(assigns[0].op == Op::kAssign);
		CHECK(assigns[0].target == MADE);
		CHECK(assigns[0].settler == NPC);
		CHECK(Count(Received(f, 3), MT::kWorkshopRequest) == 0);
		CHECK(Count(Received(f, 2), MT::kWorkshopRequest) == 0);
		f.fake->Deliver(1, Protocol::Encode(Protocol::WorkshopAnswer{ 10, alice, Op::kAssign, Why::kNoSuchSettler, BENCH, 0 }, MT::kReportWorkshopAnswer));
		const auto assignAnswers = answers(Received(f, 2));
		REQUIRE(assignAnswers.size() == 1);
		CHECK(assignAnswers[0].op == Op::kAssign);
		CHECK(assignAnswers[0].why == Why::kNoSuchSettler);
		CHECK(assignAnswers[0].refId == 0);
		CHECK(Count(Received(f, 3), MT::kWorkshopAnswer) == 0);

		// The host's own game asking is refused by the server (its pieces are its own already).
		f.fake->Deliver(1, build(6));
		const auto own = answers(Received(f, 1));
		REQUIRE(own.size() == 1);
		CHECK(own[0].seq == 6);
		CHECK(own[0].why == Why::kHostAway);
		CHECK(own[0].playerId == 0);
	}
	{
		// No host's game in the session (a dedicated server): refused at once, and the friend's piece stays their own.
		Fixture    f;
		JoinAs(f, 1, "Alice");
		JoinAs(f, 2, "Bob");
		Clear(f, { 1, 2 });
		f.fake->Deliver(1, build(7));
		const auto refused = answers(Received(f, 1));
		REQUIRE(refused.size() == 1);
		CHECK(refused[0].seq == 7);
		CHECK(refused[0].why == Why::kHostAway);
		CHECK(refused[0].refId == 0);
		CHECK(Count(Received(f, 2), MT::kWorkshopRequest) == 0);
	}
	{
		// The host's rule off: refused as such, even with the host's game there.
		Server::Options options;
		options.hostIdentity = 0x4242;
		options.rules.sharedWorkshop = false;
		Fixture f{ options };
		f.fake->SetLocal(1);
		JoinAs(f, 1, "Host", 0x4242);
		JoinAs(f, 2, "Alice");
		Clear(f, { 1, 2 });
		f.fake->Deliver(2, build(8));
		const auto refused = answers(Received(f, 2));
		REQUIRE(refused.size() == 1);
		CHECK(refused[0].why == Why::kOff);
		CHECK(Count(Received(f, 1), MT::kWorkshopRequest) == 0);
	}
}

TEST("shared workshop: the welcome names the host's own game: the host gets its own id, a friend the host's, and a dedicated server sends none")
{
	{
		Server::Options options;
		options.hostIdentity = 0x4242;
		Fixture f{ options };
		f.fake->SetLocal(1);
		const auto hostWelcome = f.Join(1, Fixture::MakeHello("Host", 0x4242));
		REQUIRE(hostWelcome);
		CHECK(hostWelcome->hostId == hostWelcome->playerId);
		const auto friendWelcome = f.Join(2, Fixture::MakeHello("Alice"));
		REQUIRE(friendWelcome);
		CHECK(friendWelcome->hostId == hostWelcome->playerId);
		CHECK(friendWelcome->hostId != friendWelcome->playerId);
	}
	{
		Fixture    f;  // a dedicated server: no host's game
		const auto welcome = f.Join(1, Fixture::MakeHello("Alice"));
		REQUIRE(welcome);
		CHECK(welcome->hostId == 0);
	}
}

TEST("shared workshop: a friend's requests past a hand's pace are refused by the server as over budget, and never reach the host's game")
{
	using Why = Protocol::WorkshopAnswer::Why;
	namespace Op = Protocol::WorkshopRequestOp;
	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t LAMP = 0x000560DF;
	constexpr std::uint32_t PIECE = 0xFF000123;
	const auto              requests = [](const Packets& a_packets) { return Decoded(a_packets, MT::kWorkshopRequest, Protocol::DecodeWorkshopRequest); };
	const auto              answers = [](const Packets& a_packets) { return Decoded(a_packets, MT::kWorkshopAnswer, Protocol::DecodeWorkshopAnswer); };
	Server::Options         options;
	options.hostIdentity = 0x4242;
	Fixture f{ options };
	f.HoldClock();
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Host", 0x4242);
	const auto alice = JoinAs(f, 2, "Alice", 0x51);
	const auto bob = JoinAs(f, 3, "Bob", 0x52);
	Clear(f, { 1, 2, 3 });

	// A modified game asks for a hundred builds at once: the first burst reaches the host's game, the rest are refused at once.
	const auto burst = WorkshopPace::PaceOf(WorkshopPace::Kind::kBuild).burst;
	for (std::uint32_t seq = 1; seq <= 100; ++seq) {
		f.fake->Deliver(2, Protocol::Encode(Protocol::WorkshopRequest{ 0, seq, Op::kBuild, BENCH, LAMP, { 1.0f, 2.0f, 3.0f }, {}, 1.0f, 0, 0 }, MT::kReportWorkshopRequest));
	}
	CHECK(requests(Received(f, 1)).size() == burst);
	const auto refused = answers(Received(f, 2));
	REQUIRE(refused.size() == 100 - burst);
	CHECK(std::ranges::all_of(refused, [](const Protocol::WorkshopAnswer& a_answer) { return a_answer.why == Why::kOverBudget && a_answer.refId == 0; }));
	CHECK(refused.front().seq == burst + 1);
	CHECK(f.LoggedSoon(std::format("server: refused player {}'s workshop requests faster than a player makes them", alice)));

	// Bob, building at his own pace meanwhile, and a scrap of Alice's (paced apart from her builds), still reach the host.
	f.fake->Deliver(3, Protocol::Encode(Protocol::WorkshopRequest{ 0, 1, Op::kBuild, BENCH, LAMP, { 1.0f, 2.0f, 3.0f }, {}, 1.0f, 0, 0 }, MT::kReportWorkshopRequest));
	f.fake->Deliver(2, Protocol::Encode(Protocol::WorkshopRequest{ 0, 200, Op::kScrap, BENCH, 0, {}, {}, 1.0f, 0, 0, PIECE }, MT::kReportWorkshopRequest));
	const auto heard = requests(Received(f, 1));
	REQUIRE(heard.size() == 2);
	CHECK(heard[0].playerId == bob);
	CHECK(heard[1].playerId == alice);
	CHECK(heard[1].op == Op::kScrap);

	// A moment later Alice's builds go again, at the pace.
	f.Advance(std::chrono::seconds{ 1 });
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(2, Protocol::Encode(Protocol::WorkshopRequest{ 0, 300, Op::kBuild, BENCH, LAMP, { 1.0f, 2.0f, 3.0f }, {}, 1.0f, 0, 0 }, MT::kReportWorkshopRequest));
	CHECK(requests(Received(f, 1)).size() == 1);
	CHECK(answers(Received(f, 2)).empty());
}

TEST("shared workshop: a request that names a form of a DLC or mod the host's game lacks is answered by the server at once, naming it, and never reaches the host's game")
{
	using Why = Protocol::WorkshopAnswer::Why;
	namespace Op = Protocol::WorkshopRequestOp;
	// The session's plugins: the host's Fallout4.esm and Shared.esp, then the friends' DLCworkshop03.esm and a light mod.
	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t LAMP = 0x000560DF;
	constexpr std::uint32_t SHARED_PIECE = 0x01000801;
	constexpr std::uint32_t DLC_PIECE = 0x02004981;
	constexpr std::uint32_t DLC_BENCH = 0x02000802;
	constexpr std::uint32_t LIGHT_PIECE = 0xFE000803;
	constexpr std::uint32_t PIECE = 0xFF000123;
	const auto requests = [](const Packets& a_packets) { return Decoded(a_packets, MT::kWorkshopRequest, Protocol::DecodeWorkshopRequest); };
	const auto answers = [](const Packets& a_packets) { return Decoded(a_packets, MT::kWorkshopAnswer, Protocol::DecodeWorkshopAnswer); };
	const auto build = [](std::uint32_t a_seq, std::uint32_t a_base, std::uint32_t a_bench) {
		return Protocol::Encode(Protocol::WorkshopRequest{ 0, a_seq, Op::kBuild, a_bench, a_base, { 1.0f, 2.0f, 3.0f }, {}, 1.0f, 0, 0 }, MT::kReportWorkshopRequest);
	};
	Server::Options options;
	options.hostIdentity = 0x4242;
	Fixture f{ options };
	f.HoldClock();
	f.fake->SetLocal(1);
	const auto join = [&](PeerId a_peer, const char* a_name, std::uint64_t a_identity, std::vector<std::string> a_full, std::vector<std::string> a_light) {
		auto hello = Fixture::MakeHello(a_name, a_identity);
		hello.plugins = Protocol::ComparedLoadOrder(a_full, a_light);
		REQUIRE(f.Join(a_peer, hello));
	};
	join(1, "Host", 0x4242, { "Fallout4.esm", "Shared.esp" }, {});
	join(2, "Alice", 0x51, { "Fallout4.esm", "DLCworkshop03.esm", "Shared.esp" }, { "Lamps.esl" });
	join(3, "Carol", 0x52, { "Fallout4.esm", "DLCworkshop03.esm", "Shared.esp" }, {});
	Clear(f, { 1, 2, 3 });
	const auto refused = [&](std::uint32_t a_seq, std::uint8_t a_op, std::uint32_t a_bench, std::uint32_t a_lacked) {
		CHECK(requests(Received(f, 1)).empty());
		CHECK(answers(Received(f, 3)).empty());
		const auto got = answers(Received(f, 2));
		REQUIRE(got.size() == 1);
		CHECK((got[0] == Protocol::WorkshopAnswer{ a_seq, 0, a_op, Why::kNoSuchForm, a_bench, a_lacked }));
		Clear(f, { 1, 2, 3 });
	};

	// A DLC's piece, which Carol's game has too and the host's lacks; a light mod's; and anything at a DLC's workbench.
	f.fake->Deliver(2, build(1, DLC_PIECE, BENCH));
	refused(1, Op::kBuild, BENCH, DLC_PIECE);
	f.fake->Deliver(2, build(2, LIGHT_PIECE, BENCH));
	refused(2, Op::kBuild, BENCH, LIGHT_PIECE);
	f.fake->Deliver(2, build(3, LAMP, DLC_BENCH));
	refused(3, Op::kBuild, DLC_BENCH, DLC_BENCH);

	// Every other kind of request, whatever of it the host's game lacks.
	const auto other = [&](const Protocol::WorkshopRequest& a_request, std::uint32_t a_lacked) {
		f.fake->Deliver(2, Protocol::Encode(a_request, MT::kReportWorkshopRequest));
		refused(a_request.seq, a_request.op, a_request.workshop, a_lacked);
	};
	other({ 0, 4, Op::kWire, BENCH, 0, {}, {}, 1.0f, PIECE, DLC_PIECE }, DLC_PIECE);
	for (const auto op : { Op::kScrap, Op::kStore, Op::kMove, Op::kRepair }) {
		other({ 0, 10u + op, op, BENCH, 0, {}, {}, 1.0f, 0, 0, DLC_PIECE }, DLC_PIECE);
	}
	for (const auto op : { Op::kAssign, Op::kSupplyLine, Op::kTransfer }) {
		other({ 0, 20u + op, op, BENCH, 0, {}, {}, 1.0f, 0, 0, SHARED_PIECE, DLC_PIECE }, DLC_PIECE);
	}

	// None of them counts against the pace of what she can ask: a whole burst of the host's own game's pieces still goes.
	const auto burst = WorkshopPace::PaceOf(WorkshopPace::Kind::kBuild).burst;
	for (std::uint32_t i = 0; i < burst; ++i) {
		f.fake->Deliver(2, build(100 + i, i % 2 == 0 ? LAMP : SHARED_PIECE, BENCH));
	}
	const auto heard = requests(Received(f, 1));
	REQUIRE(heard.size() == burst);
	CHECK(heard[0].base == LAMP);
	CHECK(heard[1].base == SHARED_PIECE);
	CHECK(answers(Received(f, 2)).empty());
}

TEST("server trust: a friend's kill its runner's game names covers that friend's kill XP, not the runner's")
{
	Fixture    f;
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	f.fake->Deliver(1, Claim(NPC));
	f.fake->Deliver(2, Damage(NPC, 0.4f));  // Bob fights it in Alice's game
	Together(f, { 1, 2, 3 });
	Clear(f, { 1, 2, 3 });

	f.fake->Deliver(1, FriendsKillAt(NPC, bob, 250.0f));
	f.fake->Deliver(2, Protocol::Encode(Protocol::XpGain{ 0, 4200.0f }, MT::kReportXp));  // Bob's game: a big kill's XP
	f.fake->Deliver(1, Protocol::Encode(Protocol::XpGain{ 0, 300.0f }, MT::kReportXp));   // Alice's: no kill of hers
	const auto toCarol = Decoded(Received(f, 3), MT::kPartyXp, Protocol::DecodeXpGain);
	REQUIRE(toCarol.size() == 1);
	CHECK(toCarol[0].playerId == bob);
	CHECK(toCarol[0].xp == 4200.0f);
}

TEST("server world: a kill move is relayed from the attacker's runner only, beside its victim")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	const auto mallory = JoinAs(f, 3, "Mallory");
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, 300.0f, 0.0f));
	f.fake->Deliver(3, StateAt(1, -90000.0f, 40000.0f));  // across the map
	// Alice's game runs a settler and a raider beside her, and says where they stand.
	f.fake->Deliver(1, Claim({ { NPC, Reason::kUnowned }, { NPC2, Reason::kUnowned } }));
	std::vector<Protocol::ActorState> states(2);
	states[0].refId = NPC, states[0].worldspace = 0x3C, states[0].x = 500.0f;
	states[1].refId = NPC2, states[1].worldspace = 0x3C, states[1].x = 800.0f;
	f.fake->Deliver(1, Protocol::Encode(states, MT::kActorStates));
	Clear(f, { 1, 2, 3 });
	constexpr std::uint32_t IDLE = 0x001EF20D;

	// Bob, beside the raider, kills it with a kill move: everyone else sees it, with his id.
	f.fake->Deliver(2, Protocol::Encode(Protocol::KillMove{ 999, 0, NPC2, IDLE }, MT::kReportKillMove));
	const auto toAlice = Decoded(Received(f, 1), MT::kKillMove, Protocol::DecodeKillMove);
	REQUIRE(toAlice.size() == 1);
	CHECK(toAlice[0].playerId == bob);
	CHECK(toAlice[0].attacker == 0u);
	CHECK(toAlice[0].victim == NPC2);
	CHECK(toAlice[0].idle == IDLE);
	CHECK(Count(Received(f, 3), MT::kKillMove) == 1);
	CHECK(Count(Received(f, 2), MT::kKillMove) == 0);
	Clear(f, { 1, 2, 3 });

	// Alice's settler kills the raider: her NPC, so hers to tell.
	f.fake->Deliver(1, Protocol::Encode(Protocol::KillMove{ 0, NPC, NPC2, IDLE }, MT::kReportKillMove));
	const auto npcMove = Decoded(Received(f, 2), MT::kKillMove, Protocol::DecodeKillMove);
	REQUIRE(npcMove.size() == 1);
	CHECK(npcMove[0].playerId == alice);
	CHECK(npcMove[0].attacker == NPC);
	Clear(f, { 1, 2, 3 });

	// Mallory, across the map, plays one on the raider, and makes Alice's settler play one: neither goes.
	f.fake->Deliver(3, Protocol::Encode(Protocol::KillMove{ 0, 0, NPC2, IDLE }, MT::kReportKillMove));
	f.fake->Deliver(3, Protocol::Encode(Protocol::KillMove{ 0, NPC, NPC2, IDLE }, MT::kReportKillMove));
	CHECK(Count(Received(f, 1), MT::kKillMove) == 0);
	CHECK(Count(Received(f, 2), MT::kKillMove) == 0);
	CHECK(f.LoggedSoon(std::format("refused player {}'s kill move far from its victim", mallory)));
	CHECK(f.LoggedSoon(std::format("refused player {}'s kill move by an NPC they don't run", mallory)));

	// A dead victim: nothing to play.
	f.fake->Deliver(1, Death(NPC2));
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(2, Protocol::Encode(Protocol::KillMove{ 0, 0, NPC2, IDLE }, MT::kReportKillMove));
	CHECK(Count(Received(f, 1), MT::kKillMove) == 0);
}

TEST("server world: a player's kill move is their fight with the victim, so its runner's game may name them its killer")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, StateAt(1, 0.0f, 0.0f));
	f.fake->Deliver(2, StateAt(1, 300.0f, 0.0f));
	f.fake->Deliver(1, Claim({ { NPC, Reason::kUnowned }, { NPC2, Reason::kUnowned } }));
	Together(f, { 1, 2 });
	Clear(f, { 1, 2 });

	// Bob kills Alice's raider with a kill move: no damage of his ever reaches her game, where the engine's pair kills it.
	// Her game's report names him, and it is his kill.
	f.fake->Deliver(2, Protocol::Encode(Protocol::KillMove{ 999, 0, NPC, 0x001EF20D }, MT::kReportKillMove));
	f.fake->Deliver(1, FriendsKillAt(NPC, bob, 250.0f));
	const auto deaths = Decoded(Received(f, 2), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(deaths.size() == 1);
	CHECK(deaths[0].playerId == alice);
	CHECK(Protocol::KillerOf(deaths[0]) == bob);
	// So his kill XP, reported by his game, is shared.
	Clear(f, { 1, 2 });
	f.fake->Deliver(2, Protocol::Encode(Protocol::XpGain{ 0, 6.0f }, MT::kReportXp));
	const auto shared = Decoded(Received(f, 1), MT::kPartyXp, Protocol::DecodeXpGain);
	REQUIRE(shared.size() == 1);
	CHECK(shared[0].playerId == bob);

	// Without his kill move (nor any damage of his), her game can't hand him the other one.
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, FriendsKillAt(NPC2, bob, 250.0f));
	const auto other = Decoded(Received(f, 2), MT::kActorDied, Protocol::DecodeActorDeath);
	REQUIRE(other.size() == 1);
	CHECK(Protocol::KillerOf(other[0]) == 0);
}

TEST("server workshop: a press on a copy of a built piece goes to its builder alone, as the presser's; one on nothing built, or on their own, goes nowhere")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	f.fake->Deliver(1, Built(Wall(0xFF001234)));
	Clear(f, { 1, 2, 3 });

	using Protocol::BuiltWant;
	f.fake->Deliver(2, Protocol::Encode(Protocol::Activation{ 999, 0xFF001234, alice, BuiltWant::kOpen }, MT::kReportActivation));
	f.fake->Deliver(2, Protocol::Encode(Protocol::Activation{ 0, 0xFF009999, alice, BuiltWant::kPress }, MT::kReportActivation));  // nothing built
	f.fake->Deliver(2, Protocol::Encode(Protocol::Activation{ 0, 0xFF001234, bob, BuiltWant::kPress }, MT::kReportActivation));    // not Bob's piece
	f.fake->Deliver(2, Protocol::Encode(Protocol::Activation{ 0, 0xFF001234, Protocol::BUILT_ELSEWHERE, BuiltWant::kPress }, MT::kReportActivation));
	f.fake->Deliver(1, Protocol::Encode(Protocol::Activation{ 0, 0xFF001234, alice, BuiltWant::kPress }, MT::kReportActivation));  // Alice's own
	Sync(f, 2);
	Sync(f, 1);

	const auto presses = Decoded(Received(f, 1), MT::kActivation, Protocol::DecodeActivation);
	REQUIRE(presses.size() == 1);
	CHECK(presses[0].playerId == bob);
	CHECK(presses[0].refId == 0xFF001234);
	CHECK(presses[0].builder == alice);  // her own piece, as her game keys it
	CHECK(presses[0].want == BuiltWant::kOpen);
	CHECK(Count(Received(f, 2), MT::kActivation) == 0);
	CHECK(Count(Received(f, 3), MT::kActivation) == 0);

	// A plugin's reference is still everyone's, as before.
	f.fake->Deliver(2, Protocol::Encode(Protocol::Activation{ 0, 0x000A1B2C }, MT::kReportActivation));
	Sync(f, 2);
	CHECK(Count(Received(f, 1), MT::kActivation) == 1);
	CHECK(Count(Received(f, 3), MT::kActivation) == 1);
}

TEST("server workshop: a press on a built piece whose builder has left goes nowhere")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Built(Wall(0xFF001234)));
	Clear(f, { 1, 2 });
	f.fake->Drop(1);
	f.fake->Deliver(2, Protocol::Encode(Protocol::Activation{ 0, 0xFF001234, alice, Protocol::BuiltWant::kClosed }, MT::kReportActivation));
	CHECK(Count(Received(f, 2), MT::kActivation) == 0);
}

TEST("server workshop: a press on a part of a built piece goes to its builder with the part's base")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Built(Wall(0xFF001234)));
	Clear(f, { 1, 2 });
	const Protocol::Activation press{ 0, 0xFF001234, alice, Protocol::BuiltWant::kPart, 0x03000BE1 };
	f.fake->Deliver(2, Protocol::Encode(press, MT::kReportActivation));
	Sync(f, 2);
	const auto presses = Decoded(Received(f, 1), MT::kActivation, Protocol::DecodeActivation);
	REQUIRE(presses.size() == 1);
	CHECK((presses[0] == Protocol::Activation{ bob, 0xFF001234, alice, Protocol::BuiltWant::kPart, 0x03000BE1 }));
}

TEST("server workshop: with three players, each friend's press on their copy's button goes to the builder alone")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	const auto carol = JoinAs(f, 3, "Carol");
	f.fake->Deliver(1, Built(Wall(0xFF001234)));
	Clear(f, { 1, 2, 3 });
	const Protocol::Activation second{ 0, 0xFF001234, alice, Protocol::BuiltWant::kPart, 0x03000BE2 };
	const Protocol::Activation first{ 0, 0xFF001234, alice, Protocol::BuiltWant::kPart, 0x03000BE1 };
	f.fake->Deliver(2, Protocol::Encode(second, MT::kReportActivation));
	f.fake->Deliver(3, Protocol::Encode(first, MT::kReportActivation));
	Sync(f, 2);
	Sync(f, 3);
	const auto presses = Decoded(Received(f, 1), MT::kActivation, Protocol::DecodeActivation);
	REQUIRE(presses.size() == 2);
	CHECK((presses[0] == Protocol::Activation{ bob, 0xFF001234, alice, Protocol::BuiltWant::kPart, 0x03000BE2 }));
	CHECK((presses[1] == Protocol::Activation{ carol, 0xFF001234, alice, Protocol::BuiltWant::kPart, 0x03000BE1 }));
	CHECK(Count(Received(f, 2), MT::kActivation) == 0);  // each friend's car follows the builder's
	CHECK(Count(Received(f, 3), MT::kActivation) == 0);
}
