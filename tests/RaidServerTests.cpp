// The players' raids on settlements (common/RaidBook.h) on the wire, in the session's file, and through a real server: a settler killed
// in a raid is dead in the raider's world and in nobody else's.

#include "ServerFixture.h"

#include "FormTranslate.h"
#include "RaidBook.h"
#include "SessionFile.h"

#include <chrono>
#include <map>
#include <set>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using Protocol::ActorDeath;
	using Protocol::OwnSettlements;
	using Protocol::RaidDead;
	using Protocol::SettlementRaid;
	using Raids = std::vector<SettlementRaid>;
	using Packets = std::vector<std::vector<std::uint8_t>>;
	using Reason = Protocol::ClaimReason;

	constexpr std::uint64_t HOST = 0x11;
	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t OTHER_BENCH = 0x000250FF;
	constexpr std::uint32_t ANNA = 0x00010001;
	constexpr std::uint32_t BORIS = 0x00010002;
	constexpr std::uint32_t CLEO = 0x00010003;

	Server::Options Hosted()
	{
		Server::Options options;
		options.hostIdentity = HOST;
		options.aliveAgainGrace = 300s;  // long, crossed with Fixture::Advance
		return options;
	}

	std::vector<std::uint8_t> Told(Raids a_raids) { return Protocol::Encode(OwnSettlements{ .raids = std::move(a_raids), .tellsOwned = false, .tellsRaids = true }); }
	std::vector<std::uint8_t> Dies(std::uint32_t a_ref, bool a_ofRaid) { return Protocol::Encode(ActorDeath{ .refId = a_ref, .ofRaid = a_ofRaid }, MT::kReportDeath); }
	std::vector<std::uint8_t> FoundDead(std::uint32_t a_ref, bool a_ofRaid) { return Protocol::Encode(ActorDeath{ .refId = a_ref, .foundDead = true, .ofRaid = a_ofRaid }, MT::kReportDeath); }
	std::vector<std::uint8_t> Offers(std::uint32_t a_ref) { return Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, Reason::kUnowned } }); }

	const SettlementRaid RAID{ .bench = BENCH, .settlers = { ANNA, BORIS } };
	const SettlementRaid OVER{ .bench = BENCH, .settlers = { ANNA, BORIS }, .over = true };

	// What a player's game makes of the server's word: the raids underway, who it kills its copy of, and who died in others' raids.
	struct Game
	{
		std::uint32_t                                      us = 0;
		Raids                                              raids;
		std::set<std::uint32_t>                            killed;
		std::map<std::uint32_t, std::vector<std::uint32_t>> raidDead;

		void Death(std::uint32_t a_ref, const std::vector<std::uint32_t>& a_raiders)
		{
			if (RaidBook::Kills(a_raiders, raids, a_ref, us)) {
				killed.insert(a_ref);
			} else {
				raidDead[a_ref] = a_raiders;
			}
		}

		void Hear(const Packets& a_packets)
		{
			for (const auto& packet : a_packets) {
				if (Protocol::PeekType(packet) == MT::kSettlementRunners) {
					raids = Protocol::DecodeSettlementRunners(packet).value().raids;
				} else if (Protocol::PeekType(packet) == MT::kActorDied) {
					const auto death = Protocol::DecodeActorDeath(packet).value();
					CHECK(!death.ofRaid);
					Death(death.refId, death.raiders);
				} else if (Protocol::PeekType(packet) == MT::kWorldState) {
					const auto world = Protocol::DecodeWorldState(packet).value();
					for (const auto ref : world.deadActors) {
						Death(ref, {});
					}
					for (const auto& one : world.raidDead) {
						Death(one.settler, one.raiders);
					}
				}
			}
		}
	};

	Game Joins(Fixture& a_f, PeerId a_peer, std::string a_name, std::uint64_t a_identity)
	{
		Game game{ .us = JoinAs(a_f, a_peer, std::move(a_name), a_identity), .raids = {}, .killed = {}, .raidDead = {} };
		game.Hear(Received(a_f, a_peer));
		return game;
	}

	void Says(Fixture& a_f, PeerId a_peer, std::vector<std::uint8_t> a_packet)
	{
		a_f.fake->Deliver(a_peer, std::move(a_packet));
		Sync(a_f, a_peer);
	}
}

TEST("raids on the wire: each message comes back as it went, and one that breaks a rule or a limit doesn't decode")
{
	const auto report = [](Raids a_raids) { return Protocol::DecodeOwnSettlements(Told(std::move(a_raids))); };
	CHECK((report({ RAID, OVER })->raids == Raids{ RAID, OVER }));
	CHECK((!report({ RAID, OVER })->tellsOwned));
	CHECK(report({}).has_value());
	CHECK((!report({ OVER, RAID })));
	CHECK((!report({ RAID, RAID })));
	CHECK((!report({ { .bench = 0xFF000800, .settlers = {} } })));
	CHECK((!report({ { .bench = BENCH, .settlers = { 0xFF000801 } } })));  // made at run time: no other world has it
	CHECK((!report({ { .bench = BENCH, .settlers = { BORIS, ANNA } } })));
	CHECK((!report({ { .bench = BENCH, .settlers = { ANNA, ANNA } } })));
	Raids many;
	for (std::uint32_t i = 0; i <= Protocol::MAX_RAIDS_EACH; ++i) {
		many.push_back({ .bench = BENCH + i });
	}
	CHECK(!report(many));
	many.pop_back();
	CHECK(report(many).has_value());
	CHECK(!Protocol::DecodeOwnSettlements(Protocol::Encode(OwnSettlements{ .tellsOwned = false })));  // tells nothing
	auto       settlers = Told({ { .bench = BENCH, .settlers = std::vector<std::uint32_t>(Protocol::MAX_RAID_SETTLERS + 1, 0) } });
	const auto tooMany = static_cast<std::uint16_t>(Protocol::MAX_RAID_SETTLERS + 1);
	std::memcpy(settlers.data() + settlers.size() - 4 * Protocol::MAX_RAID_SETTLERS - 2, &tooMany, 2);
	CHECK(!Protocol::DecodeOwnSettlements(settlers));

	const auto runners = [](Raids a_raids) { return Protocol::DecodeSettlementRunners(Protocol::Encode(Protocol::SettlementRunners{ {}, std::move(a_raids) })); };
	const Raids two{ { .bench = BENCH, .raider = 1, .settlers = { ANNA } }, { .bench = BENCH, .raider = 2, .settlers = { ANNA } } };
	CHECK(runners(two)->raids == two);
	CHECK((!runners({ two[1], two[0] })));
	CHECK(!runners({ RAID }));  // nobody's

	const auto death = [](std::vector<std::uint32_t> a_raiders) { return Protocol::DecodeActorDeath(Protocol::Encode(ActorDeath{ .refId = ANNA, .raiders = std::move(a_raiders) }, MT::kActorDied)); };
	CHECK((death({ 1, 2 })->raiders == std::vector<std::uint32_t>{ 1, 2 }));
	CHECK((!death({ 2, 1 })));
	CHECK(!death({ 0 }));
	const auto world = [](std::vector<RaidDead> a_dead) { return Protocol::DecodeWorldState(Protocol::Encode(Protocol::WorldState{ .raidDead = std::move(a_dead) })); };
	CHECK((world({ { ANNA, { 1 } } })->raidDead == std::vector<RaidDead>{ { ANNA, { 1 } } }));
	CHECK((!world({ { ANNA, {} } })));
}

TEST("raids on the wire: the largest of each fits a packet with room")
{
	std::vector<std::uint32_t> settlers;
	for (std::uint32_t i = 0; i < Protocol::MAX_RAID_SETTLERS; ++i) {
		settlers.push_back(ANNA + i);
	}
	Raids each, all;
	for (std::uint32_t i = 0; i < Protocol::MAX_PAST_RAIDS; ++i) {
		if (i < Protocol::MAX_RAIDS_EACH) {
			each.push_back({ .bench = BENCH + i, .settlers = settlers });
		}
		each.push_back({ .bench = BENCH + i, .settlers = settlers, .over = true });
		if (i < Protocol::MAX_RAIDS) {
			all.push_back({ .bench = BENCH + i, .raider = 1, .settlers = settlers });
		}
	}
	const auto report = Told(each);
	CHECK(Protocol::DecodeOwnSettlements(report).has_value());
	CHECK(report.size() < 256 * 1024);
	const auto told = Protocol::Encode(Protocol::SettlementRunners{ {}, all });
	CHECK(Protocol::DecodeSettlementRunners(told).has_value());
	CHECK(told.size() < 128 * 1024);
	std::vector<std::uint32_t> raiders;
	for (std::uint32_t i = 1; i <= Protocol::MAX_RAIDERS; ++i) {
		raiders.push_back(i);
	}
	const auto world = Protocol::Encode(Protocol::WorldState{ .raidDead = std::vector<RaidDead>(Protocol::WORLD_STATE_CHUNK, RaidDead{ ANNA, raiders }) });
	CHECK(world.size() < 768 * 1024);  // every one of a chunk with every raider there can be
}

TEST("raids on the wire: ids go through the load order, and what the other side can't name is left out")
{
	const FormIds::Mapper mapper{ { "Fallout4.esm", "A.esp", "B.esp" }, { "Fallout4.esm", "B.esp" } };
	const auto            sent = FormTranslate::Translate(Told({ { .bench = BENCH, .settlers = { ANNA, 0x01000800, 0x02000800 } }, { .bench = 0x01000801, .settlers = { ANNA } } }), mapper, FormTranslate::Way::kToSession);
	const auto            report = Protocol::DecodeOwnSettlements(sent.packet);
	REQUIRE(report.has_value());
	CHECK((report->raids == Raids{ { .bench = BENCH, .settlers = { ANNA, 0x01000800 } } }));
	const auto world = FormTranslate::Translate(Protocol::Encode(Protocol::WorldState{ .raidDead = { { 0x01000800, { 1 } }, { 0x02000800, { 1 } } } }), mapper, FormTranslate::Way::kToSession);
	CHECK((Protocol::DecodeWorldState(world.packet)->raidDead == std::vector<RaidDead>{ { 0x01000800, { 1 } } }));
}

TEST("raids in the session's file: the dead come back with whose raids, and a session with none is written as before")
{
	SessionFile::Snapshot snapshot;
	snapshot.sessionId = 5;
	snapshot.deadActors = { CLEO };
	const auto before = SessionFile::Encode(snapshot);
	std::uint16_t layout = 0;
	const TempSessionFile file;
	REQUIRE(SessionFile::Save(file.path, snapshot));
	layout = SessionFile::LayoutOf(file.path);
	CHECK(layout < SessionFile::RAID_DEAD);
	snapshot.raidDead = { { ANNA, { 1 } }, { BORIS, { 1, 2 } } };
	REQUIRE(SessionFile::Save(file.path, snapshot));
	CHECK(SessionFile::LayoutOf(file.path) == SessionFile::RAID_DEAD);
	const auto saved = SessionFile::Load(file.path);
	REQUIRE(saved.has_value());
	CHECK(saved->raidDead == snapshot.raidDead);
	CHECK(saved->deadActors == snapshot.deadActors);
	CHECK(before != SessionFile::Encode(snapshot));
}

TEST("server raids: a settler killed in the host's raid dies in the host's game alone, at once, at a join and after a load")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	auto host = Joins(f, 1, "Host", HOST);
	auto bob = Joins(f, 2, "Bob", 0x22);
	Says(f, 1, Told({ RAID }));
	bob.Hear(Received(f, 2));
	REQUIRE(bob.raids.size() == 1);  // ahead of any death
	CHECK(bob.raids[0].raider == host.us);
	Says(f, 1, Dies(ANNA, true));
	Says(f, 1, Dies(CLEO, false));  // no settler of that place
	bob.Hear(Received(f, 2));
	CHECK(bob.killed == std::set<std::uint32_t>{ CLEO });
	CHECK(bob.raidDead.contains(ANNA));

	Says(f, 1, Told({ { .bench = BENCH, .settlers = { ANNA }, .over = true } }));
	bob.Hear(Received(f, 2));
	CHECK(bob.raids.empty());
	auto carol = Joins(f, 3, "Carol", 0x33);
	CHECK(carol.killed == std::set<std::uint32_t>{ CLEO });
	CHECK((carol.raidDead[ANNA] == std::vector<std::uint32_t>{ host.us }));
	bob.killed.clear();
	Says(f, 2, Protocol::Encode(Protocol::WorldRequest{ 0, 0, Protocol::WorldRequest::kLoad }));
	bob.Hear(Received(f, 2));
	CHECK(bob.killed == std::set<std::uint32_t>{ CLEO });

	// Bob's game has it alive and offers to run it: refused, and never told dead by the reminder.
	for (int i = 0; i < 4; ++i) {
		f.Advance(301s);
		Says(f, 2, Offers(ANNA));
		Says(f, 2, Protocol::Encode(Protocol::ActorHealth{ .refId = ANNA, .health = 0.5f }, MT::kReportHealth));
	}
	bob.killed.clear();
	bob.Hear(Received(f, 2));
	CHECK(!bob.killed.contains(ANNA));
}

TEST("server raids: a friend's raid spares the host's settlers as the host's does the friend's, whoever tells the death")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	auto host = Joins(f, 1, "Host", HOST);
	auto bob = Joins(f, 2, "Bob", 0x22);
	auto carol = Joins(f, 3, "Carol", 0x33);
	Says(f, 2, Told({ RAID }));
	Says(f, 1, Dies(ANNA, false));  // the host's game ran it and tells its death
	Says(f, 2, Dies(BORIS, true));
	host.Hear(Received(f, 1));
	bob.Hear(Received(f, 2));
	carol.Hear(Received(f, 3));
	CHECK(host.killed.empty());
	CHECK(host.raidDead.contains(BORIS));
	CHECK(bob.killed == std::set<std::uint32_t>{ ANNA });  // their raid: dead in their world
	CHECK(carol.killed.empty());
	CHECK(carol.raidDead.size() == 2);
}

TEST("server raids: the raider's link drops, the settlers die, and what they bring back kills nobody else's")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	Joins(f, 1, "Host", HOST);
	auto bob = Joins(f, 2, "Bob", 0x22);
	Says(f, 1, Told({ RAID }));
	f.fake->Drop(1);
	Sync(f, 2);
	bob.Hear(Received(f, 2));
	CHECK(bob.raids.empty());
	f.fake->SetLocal(4);
	auto host = Joins(f, 4, "Host", HOST);
	CHECK(host.raids.empty());
	Says(f, 4, Told({ OVER }));
	Says(f, 4, Dies(ANNA, true));
	Says(f, 4, Dies(BORIS, true));
	bob.Hear(Received(f, 2));
	CHECK(bob.raids.empty());  // it is over: nobody hears of it
	CHECK(bob.killed.empty());
	CHECK(bob.raidDead.size() == 2);
}

TEST("server raids: one raided alone before the session, found dead by the host's game, kills nobody else's settlers")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	Joins(f, 1, "Host", HOST);
	auto bob = Joins(f, 2, "Bob", 0x22);
	Says(f, 1, Told({ { .bench = BENCH, .settlers = { ANNA }, .over = true } }));
	Says(f, 1, FoundDead(ANNA, true));
	Says(f, 1, FoundDead(BORIS, true));  // on no list: an ordinary death, said once in the log
	bob.Hear(Received(f, 2));
	CHECK(bob.killed == std::set<std::uint32_t>{ BORIS });
	CHECK(bob.raidDead.contains(ANNA));
	CHECK(f.LoggedSoon("word on a raid's dead"));
}

TEST("server raids: nobody's word but the raider's makes a death a raid's")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	auto host = Joins(f, 1, "Host", HOST);
	auto bob = Joins(f, 2, "Bob", 0x22);
	Joins(f, 3, "Carol", 0x33);
	Says(f, 3, Told({ OVER }));       // Carol's, long over
	Says(f, 2, Dies(ANNA, true));     // Bob's mark: no raid of his
	Says(f, 3, Dies(BORIS, false));   // hers, and not marked
	host.Hear(Received(f, 1));
	CHECK((host.killed == std::set<std::uint32_t>{ ANNA, BORIS }));
	auto forged = Protocol::Encode(ActorDeath{ .refId = CLEO, .raiders = { bob.us } }, MT::kReportDeath);
	Says(f, 2, forged);               // the names are the server's to fill
	host.Hear(Received(f, 1));
	CHECK(host.killed.contains(CLEO));
}

TEST("server raids: with the raid over, nobody's later word makes its dead an ordinary one, and no reminder tells it again")
{
	Fixture f{ Server::Options{ .aliveAgainGrace = 300s } };  // dedicated: with the raider gone, Bob's game waits for nobody's
	Joins(f, 1, "Ann", 0x21);
	auto bob = Joins(f, 2, "Bob", 0x22);
	Says(f, 1, Told({ RAID }));
	Says(f, 1, Dies(ANNA, true));
	Says(f, 1, Told({ OVER }));
	bob.Hear(Received(f, 2));
	Says(f, 1, Dies(ANNA, false));      // again, without the mark
	Says(f, 1, FoundDead(ANNA, false));
	Says(f, 2, Dies(ANNA, false));      // fallen in Bob's game too, by his own hand
	bob.Hear(Received(f, 2));
	CHECK(bob.killed.empty());
	f.fake->Drop(1);
	Sync(f, 2);
	for (int i = 0; i < 8; ++i) {
		f.Advance(100s);
		Says(f, 2, Offers(ANNA));
		Says(f, 2, Protocol::Encode(Protocol::ActorHealth{ .refId = ANNA, .health = 0.5f }, MT::kReportHealth));
	}
	CHECK(std::ranges::none_of(Received(f, 2), [](const auto& a_packet) { return Protocol::PeekType(a_packet) == MT::kActorDied; }));
	const auto carol = Joins(f, 3, "Carol", 0x33);
	CHECK(carol.killed.empty());
	CHECK(carol.raidDead.size() == 1);
}

TEST("server raids: two raid at once with a settler on both lists: dead for both, alive for the third")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	auto host = Joins(f, 1, "Host", HOST);
	auto bob = Joins(f, 2, "Bob", 0x22);
	auto carol = Joins(f, 3, "Carol", 0x33);
	Says(f, 1, Told({ RAID }));
	Says(f, 2, Told({ { .bench = OTHER_BENCH, .settlers = { ANNA, CLEO } } }));
	Says(f, 1, Dies(ANNA, true));
	Says(f, 1, Dies(BORIS, true));
	bob.Hear(Received(f, 2));
	carol.Hear(Received(f, 3));
	CHECK(bob.killed == std::set<std::uint32_t>{ ANNA });
	CHECK(carol.killed.empty());
	CHECK((carol.raidDead[ANNA] == std::vector<std::uint32_t>{ host.us, bob.us }));
	CHECK((carol.raidDead[BORIS] == std::vector<std::uint32_t>{ host.us }));
}

TEST("server raids: the host loads a save from before the raid, and the settler is alive for everybody again")
{
	Fixture f{ Hosted() };
	f.fake->SetLocal(1);
	auto host = Joins(f, 1, "Host", HOST);
	auto bob = Joins(f, 2, "Bob", 0x22);
	Says(f, 1, Told({ RAID }));
	Says(f, 1, Dies(ANNA, true));
	bob.Hear(Received(f, 2));
	Received(f, 1);

	f.Advance(301s);
	Says(f, 1, Protocol::Encode(Protocol::WorldRequest{ 0, 0, Protocol::WorldRequest::kLoad }));
	Says(f, 1, Told({}));
	host.Hear(Received(f, 1));
	CHECK(host.killed.empty());    // told nothing of it: their world is right
	CHECK(host.raidDead.empty());
	Says(f, 1, Offers(ANNA));      // too soon after the load
	bob.Hear(Received(f, 2));
	f.Advance(301s);
	Says(f, 1, Offers(ANNA));
	CHECK(std::ranges::any_of(Received(f, 2), [](const auto& a_packet) { return Protocol::PeekType(a_packet) == MT::kActorOwners; }));
	CHECK(f.LoggedSoon("is alive in their world again"));
	auto carol = Joins(f, 3, "Carol", 0x33);
	CHECK(carol.killed.empty());
	CHECK(carol.raidDead.empty());
}

TEST("server raids: with the shared workshop off the raids are told all the same, and the settlements aren't")
{
	auto options = Hosted();
	options.rules.sharedWorkshop = false;
	Fixture f{ options };
	f.fake->SetLocal(1);
	Joins(f, 1, "Host", HOST);
	auto bob = Joins(f, 2, "Bob", 0x22);
	Says(f, 1, Protocol::Encode(OwnSettlements{ .owned = {}, .raids = { RAID }, .tellsRaids = true }));
	bob.Hear(Received(f, 2));
	CHECK(bob.raids.size() == 1);
	auto carol = Joins(f, 3, "Carol", 0x33);
	CHECK(carol.raids.size() == 1);
}

TEST("server raids: on a dedicated server, through a restart: dead for the raider alone")
{
	const TempSessionFile file;
	Server::Options       options;
	options.sessionFile = file.path.string();
	std::uint32_t raider = 0;
	{
		Fixture f{ options };
		auto    ann = Joins(f, 1, "Ann", 0x21);
		auto    bob = Joins(f, 2, "Bob", 0x22);
		raider = bob.us;
		Says(f, 2, Told({ RAID }));
		Says(f, 2, Dies(ANNA, true));
		ann.Hear(Received(f, 1));
		CHECK(ann.killed.empty());
		CHECK(ann.raidDead.contains(ANNA));
	}
	{
		Fixture f{ options };
		auto    ann = Joins(f, 1, "Ann", 0x21);
		CHECK(ann.raids.empty());
		CHECK(ann.killed.empty());
		CHECK((ann.raidDead[ANNA] == std::vector<std::uint32_t>{ raider }));
		auto bob = Joins(f, 2, "Bob", 0x22);
		CHECK(bob.us == raider);
		CHECK(bob.killed.empty());
		CHECK(bob.raidDead.empty());
	}
}
