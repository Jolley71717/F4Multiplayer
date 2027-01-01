// Shared deaths and health of enemies on old Fallout 4 (oldgame/EnemyRules.h): two pretend games, each with its own copy of
// the same enemies, over the real server.

#include "ServerFixture.h"
#include "Test.h"

#include "oldgame/EnemyRules.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using EnemyRules::Clock;
	using EnemyRules::Why;
	using TestServer::Fixture;
	using MT = Protocol::MessageType;

	constexpr std::uint32_t RAIDER = 0x0001A001;
	constexpr std::uint32_t OTHER = 0x0001A002;
	constexpr std::uint32_t THIRD = 0x0001A003;

	// One loaded enemy as the pretend game has it.
	struct Enemy
	{
		float        health = 100.0f;
		float        maximum = 100.0f;
		std::int32_t life = 0;
		Why          why = Why::kShared;
		bool         byPlayer = false;
		bool         loaded = true;
		int          kills = 0;  // times it was killed for the session
	};

	struct Game final : EnemyRules::World
	{
		std::map<std::uint32_t, Enemy> enemies{ { RAIDER, {} }, { OTHER, {} }, { THIRD, {} } };
		std::vector<std::uint32_t>     hits;
		EnemyRules::Share              share;
		std::vector<std::string>       log;
		std::map<MT, int>              sent;
		PeerId                         peer{};

		std::optional<float> Change(std::uint32_t a_id, float a_by) override
		{
			auto& one = enemies.at(a_id);
			if (!one.loaded || one.life != 0) {
				return std::nullopt;
			}
			one.health = (std::min)(one.maximum, one.health + a_by);
			return one.health;
		}

		Why Kill(std::uint32_t a_id) override
		{
			auto& one = enemies.at(a_id);
			if (one.why == Why::kShared && one.life == 0) {
				one.life = SessionDeaths::LIFE_DYING;
				one.health = (std::min)(one.health, 0.0f);
				++one.kills;
			}
			return one.why;
		}

		// Our player's hit, whose event comes with it or not.
		void Shoot(std::uint32_t a_id, float a_damage, bool a_told = true)
		{
			Wear(a_id, a_damage);
			auto& one = enemies.at(a_id);
			one.byPlayer = one.life != 0;
			if (a_told) {
				hits.push_back(a_id);
			}
		}

		// Harm that names nobody.
		void Wear(std::uint32_t a_id, float a_damage)
		{
			auto& one = enemies.at(a_id);
			one.health -= a_damage;
			if (one.health <= 0.0f && one.life == 0) {
				one.life = SessionDeaths::LIFE_DYING;
			}
		}

		std::vector<std::vector<std::uint8_t>> Frame(Clock::time_point a_now)
		{
			std::vector<EnemyRules::Reading> readings;
			for (const auto& [id, one] : enemies) {
				if (one.loaded) {
					readings.push_back({ id, one.why, one.life, one.health, one.maximum, one.byPlayer });
				}
			}
			share.Frame(readings, std::exchange(hits, {}), a_now, *this);
			for (auto& line : share.TakeLines()) {
				log.push_back(std::move(line));
			}
			auto out = share.TakeOut();
			for (const auto& packet : out) {
				++sent[*Protocol::PeekType(packet)];
			}
			return out;
		}

		// A save loaded: these enemies stand in it.
		void Load(std::map<std::uint32_t, Enemy> a_save, Clock::time_point a_now)
		{
			share.BeforeLoad(a_now);
			hits.clear();
			enemies = std::move(a_save);
			share.Loaded(a_now);
		}

		[[nodiscard]] bool  Lies(std::uint32_t a_id) const { return enemies.at(a_id).life != 0; }
		[[nodiscard]] float Health(std::uint32_t a_id) const { return enemies.at(a_id).health; }
		[[nodiscard]] bool  Logged(std::string_view a_text) const
		{
			return std::ranges::any_of(log, [&](const auto& a_line) { return a_line.find(a_text) != std::string::npos; });
		}
	};

	// Two games on one server, the first of them the host's.
	struct Two
	{
		Fixture           server;
		Game              host;
		Game              other;
		Clock::time_point now = Clock::now();

		Two()
		{
			server.fake->SetLocal(1);
			Enter(host, 1, "Host");
			Enter(other, 2, "Friend");
		}

		void Enter(Game& a_game, PeerId a_peer, const std::string& a_name)
		{
			a_game.peer = a_peer;
			const auto welcome = server.Join(a_peer, Fixture::MakeHello(a_name));
			REQUIRE(welcome);
			a_game.share.Welcomed(welcome->playerId, welcome->sessionId, now);
		}

		void Step(Game& a_game)
		{
			for (const auto& packet : server.fake->Take(a_game.peer)) {
				a_game.share.Hear(packet, now);
			}
			for (auto& packet : a_game.Frame(now)) {
				server.fake->Deliver(a_game.peer, std::move(packet));
			}
			REQUIRE(server.fake->Settle());
		}

		void Run(int a_frames = 30)
		{
			for (int i = 0; i < a_frames; ++i) {
				now += 50ms;
				Step(host);
				Step(other);
			}
		}

		// The one of the two that runs it, and the one that does not.
		std::pair<Game*, Game*> Runner(std::uint32_t a_id)
		{
			const auto owner = host.share.Owner(a_id);
			REQUIRE(owner != 0);
			CHECK(other.share.Owner(a_id) == owner);
			return owner == 1 ? std::pair{ &host, &other } : std::pair{ &other, &host };
		}
	};

	bool Near(float a_one, float a_other) { return std::abs(a_one - a_other) < 0.5f; }

	// A game alone, told by hand what the server would.
	struct Alone
	{
		Game              game;
		Clock::time_point now = Clock::now();

		explicit Alone(std::vector<std::uint32_t> a_dead = {})
		{
			game.share.Welcomed(1, 7, now);
			World(std::move(a_dead));
		}

		void World(std::vector<std::uint32_t> a_dead)
		{
			Protocol::WorldState state;
			state.deadActors = std::move(a_dead);
			game.share.Hear(Protocol::Encode(state), now);
		}

		void Runs(std::uint32_t a_id, std::uint32_t a_player) { game.share.Hear(Protocol::Encode(std::vector<Protocol::ActorOwner>{ { a_id, a_player } }), now); }

		void Damage(std::uint32_t a_id, float a_share, std::uint32_t a_seq, std::uint32_t a_from = 2)
		{
			Protocol::ActorHealth hit;
			hit.refId = a_id;
			hit.health = a_share;
			hit.seq = a_seq;
			hit.playerId = a_from;
			game.share.Hear(Protocol::Encode(hit, MT::kActorDamaged), now);
		}

		void Died(std::uint32_t a_id, std::uint32_t a_from = 2)
		{
			game.share.Hear(Protocol::Encode(Protocol::ActorDeath{ .refId = a_id, .playerId = a_from, .killed = true }, MT::kActorDied), now);
		}

		std::vector<std::vector<std::uint8_t>> Run(int a_frames = 10)
		{
			std::vector<std::vector<std::uint8_t>> all;
			for (int i = 0; i < a_frames; ++i) {
				now += 50ms;
				for (auto& packet : game.Frame(now)) {
					all.push_back(std::move(packet));
				}
			}
			return all;
		}
	};
}

TEST("old game enemies: only placed, hostile, mortal and nameless ones are shared")
{
	const EnemyRules::Traits raider{ .placed = true, .hostile = true, .hasHealth = true };
	CHECK(EnemyRules::Judge(raider) == Why::kShared);
	const auto but = [&](auto a_change) {
		auto traits = raider;
		a_change(traits);
		return EnemyRules::Judge(traits);
	};
	CHECK(but([](auto& a_it) { a_it.placed = false; }) == Why::kNotPlaced);
	CHECK(but([](auto& a_it) { a_it.essential = true; }) == Why::kEssential);
	CHECK(but([](auto& a_it) { a_it.guarded = true; }) == Why::kProtected);
	CHECK(but([](auto& a_it) { a_it.unique = true; }) == Why::kUnique);
	CHECK(but([](auto& a_it) { a_it.hostile = false; }) == Why::kNotHostile);
	CHECK(but([](auto& a_it) { a_it.hasHealth = false; }) == Why::kNoHealth);
	CHECK(EnemyRules::Judge({}) == Why::kNotPlaced);
}

TEST("old game enemies: each player kills one, and both lie dead in both games, told once")
{
	Two two;
	two.Run();
	two.host.Shoot(RAIDER, 150.0f);
	two.other.Shoot(OTHER, 150.0f);
	two.Run(60);
	for (const auto game : { &two.host, &two.other }) {
		CHECK(game->Lies(RAIDER));
		CHECK(game->Lies(OTHER));
		CHECK(!game->Lies(THIRD));
		CHECK(game->sent[MT::kReportDeath] >= 1);
		CHECK(game->sent[MT::kReportDeath] <= 2);
	}
	CHECK(two.host.enemies[RAIDER].kills == 0);   // its own player's
	CHECK(two.other.enemies[RAIDER].kills == 1);  // for the session, once
	CHECK(two.other.enemies[OTHER].kills == 0);
	CHECK(two.host.enemies[OTHER].kills == 1);
}

TEST("old game enemies: damage of both players counts in both games, once")
{
	Two two;
	two.Run();
	const auto [runner, copy] = two.Runner(RAIDER);
	runner->Shoot(RAIDER, 20.0f);
	copy->Shoot(RAIDER, 30.0f);
	two.Run();
	CHECK(Near(runner->Health(RAIDER), 50.0f));
	CHECK(Near(copy->Health(RAIDER), 50.0f));
	CHECK(copy->sent[MT::kReportDamage] == 1);
	CHECK(runner->sent[MT::kReportDamage] == 0);  // it never comes back as the runner's own
	two.Run(60);
	CHECK(Near(runner->Health(RAIDER), 50.0f));
	CHECK(Near(copy->Health(RAIDER), 50.0f));
	CHECK(copy->sent[MT::kReportDamage] == 1);

	// The last hit is the friend's.
	copy->Shoot(RAIDER, 60.0f);
	two.Run();
	CHECK(runner->Lies(RAIDER));
	CHECK(copy->Lies(RAIDER));
	CHECK(copy->enemies[RAIDER].kills == 0);
	CHECK(runner->sent[MT::kReportDeath] + copy->sent[MT::kReportDeath] <= 2);
}

TEST("old game enemies: a hit before anyone runs it is not lost")
{
	Two two;
	two.host.Frame(two.now);  // seen, and the dead list not in yet
	two.other.Frame(two.now);
	two.other.Shoot(RAIDER, 40.0f);
	two.Run(60);
	CHECK(Near(two.host.Health(RAIDER), 60.0f));
	CHECK(Near(two.other.Health(RAIDER), 60.0f));
}

TEST("old game enemies: harm in one game that no player did is put back where another runs it")
{
	Two two;
	two.Run();
	const auto [runner, copy] = two.Runner(RAIDER);
	copy->Wear(RAIDER, 40.0f);
	two.Run();
	CHECK(Near(copy->Health(RAIDER), 100.0f));
	CHECK(Near(runner->Health(RAIDER), 100.0f));
	CHECK(copy->sent[MT::kReportDamage] == 0);
	runner->Wear(RAIDER, 40.0f);
	two.Run();
	CHECK(Near(copy->Health(RAIDER), 60.0f));
	CHECK(Near(runner->Health(RAIDER), 60.0f));
}

TEST("old game enemies: a wounded one that heals by itself where it is not run keeps the runner's health, and the log says so once")
{
	Two two;
	two.Run();
	const auto [runner, copy] = two.Runner(RAIDER);
	runner->Shoot(RAIDER, 85.0f);
	two.Run();
	CHECK(Near(copy->Health(RAIDER), 15.0f));
	const auto damage = copy->sent[MT::kReportDamage];
	float      most = 0.0f;
	for (int i = 0; i < 200; ++i) {  // ten seconds of it, at two health a second
		copy->Wear(RAIDER, -0.1f);
		two.Run(1);
		most = (std::max)(most, copy->Health(RAIDER));
	}
	CHECK(most < 17.0f);
	CHECK(Near(runner->Health(RAIDER), 15.0f));
	CHECK(copy->sent[MT::kReportDamage] == damage);
	CHECK(!copy->share.Runs(RAIDER));
	CHECK(runner->share.Runs(RAIDER));
	CHECK(std::ranges::count_if(copy->log, [](const auto& a_line) { return a_line.contains("by nothing of our player's"); }) == 1);
	// Its runner's healing is the truth and goes over.
	runner->Wear(RAIDER, -30.0f);
	two.Run();
	CHECK(std::abs(copy->Health(RAIDER) - 45.0f) < 1.0f);
}

TEST("old game enemies: a save from before the fight has the session's dead killed, once, and tells nothing new")
{
	Two two;
	two.Run();
	const auto save = two.other.enemies;
	two.host.Shoot(RAIDER, 150.0f);
	two.other.Shoot(OTHER, 150.0f);
	two.Run(60);
	const int told = two.other.sent[MT::kReportDeath];
	two.other.Load(save, two.now);
	two.Run(60);
	CHECK(two.other.Lies(RAIDER));
	CHECK(two.other.Lies(OTHER));
	CHECK(!two.other.Lies(THIRD));
	CHECK(two.other.enemies[RAIDER].kills == 1);
	CHECK(two.other.enemies[OTHER].kills == 1);
	CHECK(two.other.sent[MT::kReportDeath] == told);
	CHECK(two.other.sent[MT::kRequestWorldState] == 1);
	CHECK(!two.host.Lies(THIRD));

	// Quicksave now and load it: the bodies were dead before we looked, which is no news.
	two.other.Load(two.other.enemies, two.now);
	two.Run();
	CHECK(two.other.sent[MT::kReportDeath] == told);
	CHECK(two.other.enemies[RAIDER].kills == 1);
}

TEST("old game enemies: when the one who runs an enemy leaves, the other goes on with its health as it was")
{
	Two two;
	two.Run();
	const auto [runner, copy] = two.Runner(RAIDER);
	runner->Shoot(RAIDER, 25.0f);
	two.Run();
	for (auto& [id, one] : runner->enemies) {
		one.loaded = false;
	}
	two.Run(150);  // let go of after a while out of sight, and claimed by the other
	CHECK(two.Runner(RAIDER).first == copy);
	CHECK(Near(copy->Health(RAIDER), 75.0f));
}

TEST("old game enemies: a report told twice or late changes nothing")
{
	Alone one;
	one.Runs(RAIDER, 1);
	one.Run();
	one.Damage(RAIDER, 0.3f, 5);
	one.Damage(RAIDER, 0.3f, 5);  // twice before it is taken off
	one.Run();
	CHECK(Near(one.game.Health(RAIDER), 70.0f));
	one.Damage(RAIDER, 0.3f, 5);  // and after
	auto sent = one.Run();
	CHECK(Near(one.game.Health(RAIDER), 70.0f));
	CHECK(sent.empty());
	one.Damage(RAIDER, 0.3f, 5, 3);  // another player counts their own
	one.Run();
	CHECK(Near(one.game.Health(RAIDER), 40.0f));

	// The number starts again with a player who comes back.
	one.game.share.Hear(Protocol::Encode(Protocol::PlayerLeft{ 2 }), one.now);
	one.Damage(RAIDER, 0.1f, 5);
	one.Run();
	CHECK(Near(one.game.Health(RAIDER), 30.0f));

	// Dead: once by the word, never told on, and later hits are refused.
	one.Died(RAIDER);
	one.Run();
	CHECK(one.game.Lies(RAIDER));
	one.Died(RAIDER);
	one.Damage(RAIDER, 0.3f, 6);
	sent = one.Run(80);
	CHECK(one.game.enemies[RAIDER].kills == 1);
	CHECK(one.game.sent[MT::kReportDeath] == 0);
	REQUIRE(sent.size() >= 1u);
	const auto answer = Protocol::DecodeDamageAnswer(sent.front());
	REQUIRE(answer);
	CHECK(answer->why == Protocol::DamageAnswer::Why::kDeadThere);
}

TEST("old game enemies: a friend's last hit kills here, and is told as theirs")
{
	Alone one;
	one.Runs(RAIDER, 1);
	one.Run();
	one.Damage(RAIDER, 1.0f, 1);
	std::optional<Protocol::ActorDeath> death;
	for (const auto& packet : one.Run()) {
		if (Protocol::PeekType(packet) == MT::kReportDeath) {
			CHECK(!death);
			death = Protocol::DecodeActorDeath(packet);
		}
	}
	REQUIRE(death);
	CHECK(!death->killed);
	CHECK(death->killerId == 2u);
	CHECK((death->x == 0.0f && death->y == 0.0f && death->z == 0.0f));  // nothing goes by where it stood
}

TEST("old game enemies: what is refused there is given back here")
{
	Alone one;
	one.Runs(RAIDER, 2);
	one.Run();
	one.game.Shoot(RAIDER, 30.0f);
	std::uint32_t seq = 0;
	for (const auto& packet : one.Run()) {
		if (Protocol::PeekType(packet) == MT::kReportDamage) {
			seq = Protocol::DecodeActorHealth(packet)->seq;
		}
	}
	REQUIRE(seq != 0);
	CHECK(Near(one.game.Health(RAIDER), 70.0f));
	const auto refusal = Protocol::Encode(Protocol::DamageAnswer{ RAIDER, seq, 2, Protocol::DamageAnswer::Why::kHeldTooLong, 0.3f }, MT::kDamageAnswer);
	one.game.share.Hear(refusal, one.now);
	one.Run();
	CHECK(Near(one.game.Health(RAIDER), 100.0f));
	one.game.Shoot(RAIDER, 30.0f);
	one.Run();
	one.game.share.Hear(refusal, one.now);  // again: that hit is dealt with
	one.Run();
	CHECK(Near(one.game.Health(RAIDER), 70.0f));
}

TEST("old game enemies: essential, protected, unique and friendly ones are left alone, with the reason in the log")
{
	Alone one;
	one.game.enemies[RAIDER].why = Why::kEssential;
	one.game.enemies[OTHER].why = Why::kNotHostile;
	one.Run();
	one.Died(RAIDER);
	one.Damage(OTHER, 0.5f, 1);
	one.Run(80);
	CHECK(!one.game.Lies(RAIDER));
	CHECK(one.game.enemies[RAIDER].kills == 0);
	CHECK(one.game.Logged("it is essential here"));
	CHECK(Near(one.game.Health(OTHER), 100.0f));
	CHECK(one.game.Logged("it is not hostile to our player"));
	one.game.Shoot(OTHER, 150.0f);
	one.Run();
	CHECK(one.game.sent[MT::kReportDeath] == 0);
}

TEST("old game enemies: nothing is killed or claimed for what the session does not say")
{
	Alone one{ std::vector<std::uint32_t>{ OTHER } };
	one.game.enemies[THIRD].life = SessionDeaths::LIFE_DEAD;  // dead in the save
	one.Run();
	CHECK(!one.game.Lies(RAIDER));
	CHECK(one.game.enemies[OTHER].kills == 1);
	CHECK(one.game.sent[MT::kReportDeath] == 0);

	// An older save, where all three live. The session names none of them now, so none dies.
	one.game.Load({ { RAIDER, {} }, { OTHER, {} }, { THIRD, {} } }, one.now);
	const int claims = one.game.sent[MT::kClaimActors];
	one.Run();
	CHECK(one.game.sent[MT::kClaimActors] == claims);  // the dead are not in yet
	one.World({});
	one.Run(80);
	CHECK(!one.game.Lies(RAIDER));
	CHECK(!one.game.Lies(OTHER));
	CHECK(!one.game.Lies(THIRD));
	CHECK(one.game.sent[MT::kClaimActors] > claims);
}

TEST("old game enemies: a death outside a session is not told later")
{
	Alone one;
	one.Run();
	one.game.share.Left(one.now);
	one.game.Shoot(RAIDER, 150.0f);
	one.Run();
	one.game.share.Welcomed(1, 7, one.now);
	one.World({});
	one.Run();
	CHECK(one.game.sent[MT::kReportDeath] == 0);
}
